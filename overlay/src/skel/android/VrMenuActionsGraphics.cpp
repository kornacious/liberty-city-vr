// VR menu action handlers: Settings, Audio/Language, Simulation, Graphics, Weapons, Assets, Lighting, Water, Traffic, Ragdoll, Deformation.
#include "common.h"
#include "VrDebugInternal.h"
#include "QuestProfiler.h"
#include "PhysicsDirector.h"
#include "VehicleVisualDirector.h"
#include "OculusVR.h"
#include "QuestGameSettings.h"
#include "QuestAudio.h"
#include "QuestHrtf.h"
#include "SimulationReplay.h"
#include "VehicleDeformation.h"
#include "xr_vulkan_session.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "vulkan/rwvk.h"
#include "vulkan/DebugVisualization.h"
#include "Renderer.h"
#include "WorldSession.h"
#include "Shadows.h"
#include "VrCullViz.h"
#include "VrWorldLod.h"

namespace androidgame {

bool
HandleVrMenuActionsGraphics(const VrMenuActionContext &ctx)
{
	const bool selectPulse = ctx.selectPulse;
	const bool increasePulse = ctx.increasePulse;
	const bool decreasePulse = ctx.decreasePulse;
	const bool positivePulse = ctx.positivePulse;
	const int repeatMagnitude = ctx.repeatMagnitude;
	const double now = ctx.now;
	(void)selectPulse; (void)increasePulse; (void)decreasePulse;
	(void)positivePulse; (void)repeatMagnitude; (void)now;

	if(gVrMenuPage == VR_MENU_PAGE_SETTINGS &&
	   (positivePulse || decreasePulse)){
		const int category = gVrMenuSelection;
		gVrMenuPage = QuestSettingsCategories[category].page;
		if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS){
			const char *root = platform::gameDataRoot();
			gVrUpstateAvailable = !WorldSession::IsViewer() && QuestUpstate::Available(root);
			gVrUpstateRequested = gVrUpstateAvailable && QuestUpstate::Requested(root);
			gVrUpstateSaveFailed = false;
		}
		if(category != VR_MAIN_ABOUT) *CurrentMenuSelection() = 0;
		if(category == VR_MAIN_VEHICLE_SETTINGS) gVrVehicleSubpage = 0;
		if(category == VR_MAIN_CHEATS) OpenCheatMenu();
		if(category == VR_MAIN_ABOUT) {
			gVrWelcomeFirstRun = false;
			gVrWelcomePending = false;
			gVrAboutDismissArmed = false;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_AUDIO && (positivePulse || decreasePulse)) {
		const int row = *CurrentMenuSelection();
		const int direction = decreasePulse ? -1 : 1;
		if(row == QuestGameSettings::RadioBoard) {
			gVrMenuPage = VR_MENU_PAGE_RADIO;
			gVrRadioSelection = 0;
		} else if(row == QuestGameSettings::HrtfProfile) {
			const int cur = int(QuestHrtf::GetHeadProfile());
			const auto next = QuestHrtfProfiles::ClampProfile(
				(cur + QuestHrtfProfiles::HRTF_PROFILE_COUNT + direction) %
				QuestHrtfProfiles::HRTF_PROFILE_COUNT);
			if(next == QuestHrtfProfiles::HRTF_PROFILE_CUSTOM && !QuestHrtf::HasCustomTable()){
				const char *storage = platform::storageRoot();
				if(storage && storage[0]){
					const std::string hrirPath = std::string(storage) + "/custom_hrtf.hrir";
					QuestHrtf::LoadCustomTable(hrirPath.c_str());
				}
			}
			QuestHrtf::SetHeadProfile(next);
			SaveVrInteger("HrtfHeadProfile", int(next));
		} else if(row == QuestGameSettings::DashboardRadio3D) {
			const bool next = !QuestAudio::IsDashboardRadio3DEnabled();
			QuestAudio::SetDashboardRadio3DEnabled(next);
			SaveVrInteger("DashboardRadio3D", next ? 1 : 0);
		} else if(row == QuestGameSettings::AudioDefaults) {
			QuestGameSettings::AudioAction(row, direction);
			QuestHrtf::SetHeadProfile(QuestHrtfProfiles::HRTF_PROFILE_KEMAR);
			SaveVrInteger("HrtfHeadProfile", int(QuestHrtfProfiles::HRTF_PROFILE_KEMAR));
			QuestAudio::SetDashboardRadio3DEnabled(true);
			SaveVrInteger("DashboardRadio3D", 1);
		} else if(row == QuestGameSettings::AudioBack) ReturnFromCurrentMenuPage();
		else QuestGameSettings::AudioAction(row, direction);
	}else if(gVrMenuPage == VR_MENU_PAGE_LANGUAGE && (positivePulse || decreasePulse)) {
		const int row = *CurrentMenuSelection();
		if(row == QuestGameSettings::LanguageBack) ReturnFromCurrentMenuPage();
		else QuestGameSettings::LanguageAction(row, decreasePulse ? -1 : 1);
	}else if(gVrMenuPage == VR_MENU_PAGE_SIMULATION &&
	         (positivePulse || decreasePulse)){
		const int row = *CurrentMenuSelection();
		if(row == SimulationReplayMenuRows-1) ReturnFromCurrentMenuPage();
		else if(SimulationReplayMenuAction(row, decreasePulse ? -1 : 1)) gVrMenuVisible = false;
	}else if(gVrMenuPage == VR_MENU_PAGE_VISUALIZATION && (positivePulse || decreasePulse)){
            using namespace rw::vulkan::DebugVisualization;
            auto &s=Get();
            const int row=gVrVisualizationSelection, direction=decreasePulse?-1:1;
            if(row==VR_VIZ_BACK) ReturnFromCurrentMenuPage();
            else if(row==VR_VIZ_RESET) Reset();
            else if(row==VR_VIZ_MESH) s.mesh=(s.mesh+MeshCount+direction)%MeshCount;
            else if(row==VR_VIZ_SHADING) s.shading=(s.shading+ShadingCount+direction)%ShadingCount;
            else if(row==VR_VIZ_BOUNDS) s.bounds=!s.bounds;
            else if(row==VR_VIZ_COLLISION) s.collision=!s.collision;
            else if(row==VR_VIZ_VELOCITY) s.velocity=!s.velocity;
            else if(row==VR_VIZ_RANGE) s.range=s.range==25?(direction>0?50:100):s.range==50?(direction>0?100:25):(direction>0?25:50);
            else if(row>=VR_VIZ_FIRST_LAYER && row<VR_VIZ_RESET) s.visible[row-VR_VIZ_FIRST_LAYER]=!s.visible[row-VR_VIZ_FIRST_LAYER];
        }else if(gVrMenuPage == VR_MENU_PAGE_PERFORMANCE && (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		if(gVrPerformanceSelection == VR_PERF_CPU_PERFORMANCE){
			if(xrvk::isPerformanceModeSupported()){
				gQuestCpuPerformanceMode =
					(gQuestCpuPerformanceMode+direction+
					 QUEST_CPU_PERFORMANCE_COUNT)%
					QUEST_CPU_PERFORMANCE_COUNT;
				if(gQuestCpuPerformanceMode <=
				   QUEST_CPU_PERFORMANCE_SUSTAINED){
					gQuestCpuPerformanceSavedMode =
						gQuestCpuPerformanceMode;
					SaveVrInteger("CpuPerformanceMode",
						gQuestCpuPerformanceSavedMode);
				}
				xrvk::setPerformanceMode(gQuestCpuPerformanceMode);
			}
		}else if(gVrPerformanceSelection == VR_PERF_GPU_PERFORMANCE){
			if(xrvk::isPerformanceModeSupported()){
				gQuestGpuPerformanceMode =
					(gQuestGpuPerformanceMode+direction+
					 QUEST_CPU_PERFORMANCE_COUNT)%
					QUEST_CPU_PERFORMANCE_COUNT;
				SaveVrInteger("GpuPerformanceMode",
				              gQuestGpuPerformanceMode);
				xrvk::setGpuPerformanceMode(gQuestGpuPerformanceMode);
			}
		}else if(gVrPerformanceSelection == VR_PERF_FOVEATION){
			if(xrvk::isFoveationSupported()){
				gFoveationLevel = (gFoveationLevel+(positivePulse?1:xrvk::FOVEATION_LEVEL_COUNT-1))%xrvk::FOVEATION_LEVEL_COUNT;
				SaveVrInteger("FoveationLevel", gFoveationLevel);
				xrvk::setFoveationLevel(gFoveationLevel);
			}
		}else if(gVrPerformanceSelection == VR_PERF_EYE_TRACKED_FOVEATION){
			if(xrvk::isEyeTrackedFoveationSupported()){
				gEyeTrackedFoveation = !gEyeTrackedFoveation;
				SaveVrInteger("EyeTrackedFoveation", gEyeTrackedFoveation);
				xrvk::setEyeTrackedFoveationEnabled(gEyeTrackedFoveation != 0);
			}
		}else if(gVrPerformanceSelection == VR_PERF_DYNAMIC_RESOLUTION){
			gDynamicResolution = !gDynamicResolution;
			SaveVrInteger("DynamicResolution", gDynamicResolution);
			xrvk::setDynamicResolutionEnabled(gDynamicResolution != 0);
		}else if(gVrPerformanceSelection == VR_PERF_SPACE_WARP){
			if(xrvk::isSpaceWarpSupported()){
				gSpaceWarp = !gSpaceWarp;
				SaveVrInteger("SpaceWarp", gSpaceWarp);
				if(gSpaceWarp) rw::vulkan::setDepthSamplingRequested(1);
				xrvk::setSpaceWarpEnabled(gSpaceWarp != 0);
			}
		}else if(gVrPerformanceSelection == VR_PERF_VISIBILITY_MASK){
			if(xrvk::isVisibilityMaskSupported()){
				gVisibilityMask = !gVisibilityMask;
				SaveVrInteger("VisibilityMask", gVisibilityMask);
				xrvk::setVisibilityMaskEnabled(gVisibilityMask != 0);
			}
		}else if(gVrPerformanceSelection == VR_PERF_DEPTH_LAYER){
			gDepthLayerSubmit = !gDepthLayerSubmit;
			SaveVrInteger("DepthLayerSubmit", gDepthLayerSubmit);
			if(gDepthLayerSubmit) rw::vulkan::setDepthSamplingRequested(1);
			xrvk::setDepthLayerEnabled(gDepthLayerSubmit != 0);
		}else if(gVrPerformanceSelection == VR_PERF_LATE_LATCH){
			gLateLatch = !gLateLatch;
			SaveVrInteger("LateLatch", gLateLatch);
			xrvk::setLateLatchEnabled(gLateLatch != 0);
		}else if(gVrPerformanceSelection == VR_PERF_PDA_COMPOSITOR_LAYER){
			if(xrvk::isPdaCompositorLayerSupported()){
				gPdaCompositorLayer = !gPdaCompositorLayer;
				SaveVrInteger("PdaCompositorLayer", gPdaCompositorLayer);
				xrvk::setPdaCompositorLayerEnabled(gPdaCompositorLayer != 0);
			}
		}else if(gVrPerformanceSelection == VR_PERF_BACK){
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_OPTIMIZATIONS && (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		if(gVrOptimizationSelection == VR_OPT_WORLD_LOD){
			gWorldLodMode = (gWorldLodMode+(positivePulse?1:WorldLodPolicy::Count-1))%WorldLodPolicy::Count;
			SaveVrInteger("WorldLodMode",gWorldLodMode);
			VrWorldLod::SetMode(gWorldLodMode);
		}else if(gVrOptimizationSelection == VR_OPT_LOD_FADE){
			gLodFadeTransitions=!gLodFadeTransitions;
			SaveVrInteger("LodFadeTransitions",gLodFadeTransitions);
			VrWorldLod::SetFadeTransitions(gLodFadeTransitions!=0);
		}else if(gVrOptimizationSelection == VR_OPT_OCCLUSION){
			gOcclusionCullingMode =
				(gOcclusionCullingMode+direction+
				 VR_OCCLUSION_CULLING_MODE_COUNT)%
				VR_OCCLUSION_CULLING_MODE_COUNT;
			CRenderer::SetVrOcclusionCullingMode(gOcclusionCullingMode);
			SaveVrInteger("OcclusionCullingModeV2", gOcclusionCullingMode);
			// Keep older builds able to honour the explicit OFF fallback.
			SaveVrInteger("OcclusionCulling",
				gOcclusionCullingMode != VR_OCCLUSION_CULLING_OFF ? 1 : 0);
		}else if(gVrOptimizationSelection == VR_OPT_WORLD_OCCLUSION){
			gWorldOcclusion=!gWorldOcclusion;
			SaveVrInteger("WorldOcclusion",gWorldOcclusion);
			if(gWorldOcclusion) rw::vulkan::setDepthSamplingRequested(1);
			rw::vulkan::setWorldOcclusionEnabled(gWorldOcclusion);
		}else if(gVrOptimizationSelection == VR_OPT_WORLD_BACKFACE){
			gWorldBackface=!gWorldBackface;
			SaveVrInteger("WorldBackface",gWorldBackface);
			rw::vulkan::setWorldBackfaceEnabled(gWorldBackface);
		}else if(gVrOptimizationSelection == VR_OPT_STATIC_MESH_CULL){
			gStaticMeshCull = !gStaticMeshCull;
			SaveVrInteger("StaticMeshCull", gStaticMeshCull);
			rw::vulkan::setStaticMeshCullEnabled(gStaticMeshCull);
		}else if(gVrOptimizationSelection == VR_OPT_FXAA_INTEGER){
			gFxaaIntegerStencil=!gFxaaIntegerStencil;
			SaveVrInteger("FxaaIntegerStencil",gFxaaIntegerStencil);
			rw::vulkan::setFxaaIntegerStencilEnabled(gFxaaIntegerStencil);
		}else if(gVrOptimizationSelection == VR_OPT_OPAQUE_WORLD){
			gOpaqueWorldAlphaFastPath = !gOpaqueWorldAlphaFastPath;
			SaveVrInteger("OpaqueWorldAlphaFastPath", gOpaqueWorldAlphaFastPath);
			rw::vulkan::setOpaqueWorldAlphaFastPathEnabled(gOpaqueWorldAlphaFastPath);
		}else if(gVrOptimizationSelection == VR_OPT_MASKED_ALPHA_SKIP){
			gMaskedAlphaPassSkip = !gMaskedAlphaPassSkip;
			SaveVrInteger("MaskedAlphaPassSkip", gMaskedAlphaPassSkip);
			rw::vulkan::setMaskedAlphaPassSkipEnabled(gMaskedAlphaPassSkip);
		}else if(gVrOptimizationSelection == VR_OPT_CLASSIC_FOLIAGE_CUTOUT){
			gClassicFoliageCutout = !gClassicFoliageCutout;
			SaveVrInteger("ClassicFoliageCutout", gClassicFoliageCutout);
			rw::vulkan::setClassicFoliageCutoutEnabled(gClassicFoliageCutout);
		}else if(gVrOptimizationSelection == VR_OPT_OPAQUE_MESH_BATCH){
			gOpaqueMeshBatch = !gOpaqueMeshBatch;
			SaveVrInteger("OpaqueMeshBatch", gOpaqueMeshBatch);
			rw::vulkan::setOpaqueMeshBatchEnabled(gOpaqueMeshBatch);
		}else if(gVrOptimizationSelection == VR_OPT_STATIC_INSTANCES){
			gStaticInstances = !gStaticInstances;
			SaveVrInteger("StaticInstances", gStaticInstances);
			rw::vulkan::setStaticInstancesEnabled(gStaticInstances);
		}else if(gVrOptimizationSelection == VR_OPT_STATIC_SUBMISSION_CACHE){
			gStaticSubmissionCache = !gStaticSubmissionCache;
			SaveVrInteger("StaticSubmissionCache", gStaticSubmissionCache);
			rw::vulkan::setStaticSubmissionCacheEnabled(gStaticSubmissionCache);
		}else if(gVrOptimizationSelection == VR_OPT_STATIC_ARRAY_BATCH){
			gStaticArrayBatch = !gStaticArrayBatch;
			SaveVrInteger("StaticArrayBatch", gStaticArrayBatch);
			rw::vulkan::setStaticArrayBatchEnabled(gStaticArrayBatch);
		}else if(gVrOptimizationSelection == VR_OPT_CROSS_ARRAY_BATCH){
			gCrossArrayBatch = !gCrossArrayBatch;
			SaveVrInteger("CrossArrayBatch", gCrossArrayBatch);
			rw::vulkan::setCrossArrayBatchEnabled(gCrossArrayBatch);
		}else if(gVrOptimizationSelection == VR_OPT_OPAQUE_ORDER){
			gOpaqueOrderExperiment = !gOpaqueOrderExperiment;
			SaveVrInteger("OpaqueOrderExperiment", gOpaqueOrderExperiment);
			rw::vulkan::setOpaqueOrderEnabled(gOpaqueOrderExperiment);
		}else if(gVrOptimizationSelection == VR_OPT_BACK){
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_DIAGNOSTICS && (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		if(gVrDiagnosticsSelection == VR_DIAG_PROFILER){
			gProfilerDisplayMode = (gProfilerDisplayMode+direction+4)%4;
			QuestProfilerSetDisplayMode(gProfilerDisplayMode);
			SaveVrInteger("ShowProfiler", gProfilerDisplayMode);
		}else if(gVrDiagnosticsSelection == VR_DIAG_ACTIVE_PROFILING){
			const bool active = !QuestProfilerIsRecording();
			QuestProfilerSetEnabled(active);
			SaveVrInteger("ActivePerformanceProfiling", active ? 1 : 0);
		}else if(gVrDiagnosticsSelection == VR_DIAG_RENDERER_LOG){
			gRenderDiagnostics = !gRenderDiagnostics;
			SaveVrInteger("RenderDiagnostics", gRenderDiagnostics);
			rw::vulkan::setRenderDiagnostics(gRenderDiagnostics);
		}else if(gVrDiagnosticsSelection == VR_DIAG_VISUALIZATION){
			gVrMenuPage = VR_MENU_PAGE_VISUALIZATION;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		}else if(gVrDiagnosticsSelection == VR_DIAG_CULL_VIZ){
			VrCullViz::Toggle();
		}else if(gVrDiagnosticsSelection == VR_DIAG_QUICK_START){
			gQuestQuickTestStart = !gQuestQuickTestStart;
			SaveVrInteger("QuickTestStart", gQuestQuickTestStart ? 1 : 0);
#endif
		}else if(gVrDiagnosticsSelection == VR_DIAG_SIMULATION && IsSimulationReplayAvailable()){
			gVrMenuPage = VR_MENU_PAGE_SIMULATION;
			*CurrentMenuSelection() = 0;
			SimulationReplayMenuAction(-1, 0);
		}else if(gVrDiagnosticsSelection == VR_DIAG_BACK){
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_GRAPHICS &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		const int step = direction*Max(1, repeatMagnitude);
		if(gVrGraphicsSelection == VR_GRAPHICS_RENDER_SCALE){
			const auto &scales = xrvk::kRenderScalePresets;
			int index = 0;
			for(int i = 0; i < (int)ARRAY_SIZE(scales); i++)
				if(scales[i] == gQuestRenderScalePercent)
					index = i;
			index = (index+direction+(int)ARRAY_SIZE(scales)) %
				(int)ARRAY_SIZE(scales);
			gQuestRenderScalePercent = scales[index];
			SaveVrInteger("RenderScalePercent", gQuestRenderScalePercent);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_REFRESH_RATE){
			int rates[16];
			int count = androidgame::GetSupportedRefreshRates(rates, 16);
			if(count <= 0){
				static const int fallbackRates[] = { 72, 80, 90, 120 };
				count = (int)(sizeof(fallbackRates)/sizeof(fallbackRates[0]));
				for(int i = 0; i < count; i++)
					rates[i] = fallbackRates[i];
			}
			int index = 0;
			for(int i = 0; i < count; i++)
				if(rates[i] == gQuestRefreshRateHz)
					index = i;
			index = (index + direction + count) % count;
			gQuestRefreshRateHz = rates[index];
			SaveVrInteger("RefreshRate", gQuestRefreshRateHz);
			androidgame::SetPreferredRefreshRate(gQuestRefreshRateHz);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_MSAA){
			gQuestMsaaSamples = gQuestMsaaSamples >= 4 ? 1 :
				gQuestMsaaSamples >= 2 ? 4 : 2;
			SaveVrInteger("MsaaSamples", gQuestMsaaSamples);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_FXAA){
			gSpatialAaMode = !gSpatialAaMode;
			SaveFxaa();
		}else if(gVrGraphicsSelection == VR_GRAPHICS_RCAS_SHARPENING){
			gRcasSharpening = clamp(gRcasSharpening+step*10, 0, 100);
			SaveVrInteger("RcasSharpening", gRcasSharpening);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_COMPOSITOR_SHARPENING){
			if(xrvk::isCompositorSharpeningSupported()){
				gCompositorSharpening = (gCompositorSharpening+(positivePulse?1:xrvk::COMPOSITOR_SHARPENING_COUNT-1))%xrvk::COMPOSITOR_SHARPENING_COUNT;
				SaveVrInteger("CompositorSharpening", gCompositorSharpening);
				xrvk::setCompositorSharpeningMode(gCompositorSharpening);
			}
		}else if(gVrGraphicsSelection == VR_GRAPHICS_MAX_ANISOTROPY){
			static const int anisoLevels[] = { 1, 4, 8, 16 };
			int index = 0;
			for(int i = 0; i < (int)ARRAY_SIZE(anisoLevels); i++)
				if(anisoLevels[i] == gMaxAnisotropy)
					index = i;
			index = (index+direction+(int)ARRAY_SIZE(anisoLevels))%
				(int)ARRAY_SIZE(anisoLevels);
			gMaxAnisotropy = anisoLevels[index];
			SaveVrInteger("MaxAnisotropy", gMaxAnisotropy);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_MIPMAPS){
			gGenerateMipmaps = !gGenerateMipmaps;
			SaveVrInteger("GenerateMipmaps", gGenerateMipmaps);
			rw::vulkan::setGenerateMipmaps(gGenerateMipmaps);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_DRAW_DISTANCE){
			QuestGameSettings::AdjustDrawDistance(direction);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_PS2_ALPHA){
			gPs2AlphaTest = !gPs2AlphaTest;
			SaveVrInteger("Ps2AlphaTest", gPs2AlphaTest);
			rw::vulkan::setPs2AlphaTestEnabled(gPs2AlphaTest);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_FOLIAGE){
			gFoliageSoftness = (gFoliageSoftness+4+direction)%4;
			SaveVrInteger("FoliageSoftness", gFoliageSoftness);
		}else if(gVrGraphicsSelection == VR_GRAPHICS_CURVED_THEATER){
			if(xrvk::isCurvedTheaterSupported()){
				gCurvedTheater = !gCurvedTheater;
				SaveVrInteger("CurvedTheater", gCurvedTheater);
				xrvk::setCurvedTheaterEnabled(gCurvedTheater != 0);
			}
		}else if(gVrGraphicsSelection == VR_GRAPHICS_LIGHTING){
			gVrMenuPage = VR_MENU_PAGE_LIGHTING;
			gVrLightingSelection = 0;
		}else if(gVrGraphicsSelection == VR_GRAPHICS_WATER){
			gVrMenuPage = VR_MENU_PAGE_WATER;
			gVrWaterSelection = 0;
		}else if(gVrGraphicsSelection == VR_GRAPHICS_PERFORMANCE){
			gVrMenuPage = VR_MENU_PAGE_PERFORMANCE;
			gVrPerformanceSelection = 0;
		}else if(gVrGraphicsSelection == VR_GRAPHICS_OPTIMIZATIONS){
			gVrMenuPage = VR_MENU_PAGE_OPTIMIZATIONS;
			gVrOptimizationSelection = 0;
		}else if(gVrGraphicsSelection == VR_GRAPHICS_DIAGNOSTICS){
			gVrMenuPage = VR_MENU_PAGE_DIAGNOSTICS;
			gVrDiagnosticsSelection = 0;
		}else if(gVrGraphicsSelection == VR_GRAPHICS_BACK){
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_WEAPONS &&
	         (positivePulse || decreasePulse)){
		if(gVrWeaponsSelection == VR_WEAPONS_DUAL_WIELD){
			OculusVR::ToggleQuestDualWield(OculusVR::GetQuestCalibrationWeaponType(1));
		}else if(gVrWeaponsSelection == VR_WEAPONS_SCOPE_AIM){
			OculusVR::CycleQuestScopeAimMode(decreasePulse ? -1 : 1);
		}else{
			const int weaponSetting =
				QuestWeaponSettingForWeaponItem(gVrWeaponsSelection);
			if(weaponSetting >= 0 && weaponSetting <
			   OculusVR::GetQuestWeaponSettingCount())
				OculusVR::ToggleQuestWeaponSetting(weaponSetting);
			else if(gVrWeaponsSelection == VR_WEAPONS_VIRTUAL_STOCK){
				gVirtualStock = gVirtualStock ? 0 : 1;
				SaveVrInteger("VirtualStock", gVirtualStock);
			}else if(gVrWeaponsSelection == VR_WEAPONS_AIM_SMOOTHING){
				gAimSmoothing = gAimSmoothing ? 0 : 1;
				SaveVrInteger("AimSmoothing", gAimSmoothing);
			}else if(gVrWeaponsSelection == VR_WEAPONS_HAND_STYLE){
				WorldSession::vrHandStyle = WorldSession::vrHandStyle != 0 ? 0 : 1;
				SaveVrInteger("VrHandStyle", WorldSession::vrHandStyle);
			}else if(gVrWeaponsSelection == VR_WEAPONS_CALIBRATION){
				gVrMenuPage = VR_MENU_PAGE_CALIBRATION;
				gVrCalibrationSelection = 0;
				gVrCalibrationGroup = -1;
				gVrCalibrationNotice[0] = '\0';
			}else if(gVrWeaponsSelection == VR_WEAPONS_BACK){
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			}
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		if(gVrModelAssetsSelection == VR_MODEL_ASSETS_PRESET){
			ModelSets::CycleRequested(direction);

#ifdef __ANDROID__
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_TEXTURES){
			ModelSets::ToggleAstcTextures();
#endif
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_NEO){
			gNeoEffects=!gNeoEffects;SaveVrInteger("XboxNeoEffects",gNeoEffects);
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_DROPLETS){
			gNeoDroplets=!gNeoDroplets;SaveVrInteger("XboxNeoDroplets",gNeoDroplets);
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_SKIN){
			QuestGameSettings::CycleSkin(direction);
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_UPSTATE && gVrUpstateAvailable){
			gVrUpstateSaveFailed = !QuestUpstate::Request(platform::gameDataRoot(), !gVrUpstateRequested);
			if(!gVrUpstateSaveFailed) gVrUpstateRequested = !gVrUpstateRequested;
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_TRI_PACK && positivePulse){
			gVrMenuPage = VR_MENU_PAGE_TRI_PACK;
			gVrTriPackSelection = 0;
			gVrTriPackSaveFailed = false;
#endif
		}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_BACK &&
		         positivePulse)
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
	}else if(gVrMenuPage == VR_MENU_PAGE_TRI_PACK && (positivePulse || decreasePulse)){
		if(gVrTriPackSelection == 10 && positivePulse)
			gVrMenuPage = VR_MENU_PAGE_MODEL_ASSETS;
		else if(gVrTriPackSelection == 0 && ModelSets::IsTriPackAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackRequested(!ModelSets::IsTriPackRequested());
		else if(gVrTriPackSelection == 1 && ModelSets::IsTriPackPoliceAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackPoliceBetaRequested(!ModelSets::IsTriPackPoliceBetaRequested());
		else if(gVrTriPackSelection == 2 && ModelSets::IsTriPackHudAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackHudRequested(!ModelSets::IsTriPackHudRequested());
		else if(gVrTriPackSelection == 3 && ModelSets::IsTriPackWeaponsAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackWeaponsRequested(!ModelSets::IsTriPackWeaponsRequested());
		else if(gVrTriPackSelection >= 4 && gVrTriPackSelection <= 6 &&
		        ModelSets::IsTriPackVehicleOptionsAvailable() && ModelSets::IsTriPackRequested() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::CycleTriPackVehicleOption(
				static_cast<ModelSets::eTriPackVehicleOption>(gVrTriPackSelection - 4),
				positivePulse ? 1 : -1);
		else if(gVrTriPackSelection == 7 && ModelSets::IsTriPackFontsAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackFontsRequested(!ModelSets::IsTriPackFontsRequested());
		else if(gVrTriPackSelection == 8 && ModelSets::IsTriPackParticlesAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackParticlesRequested(!ModelSets::IsTriPackParticlesRequested());
		else if(gVrTriPackSelection == 9 && ModelSets::IsTriPackClaudeAvailable() && !WorldSession::IsViewer())
			gVrTriPackSaveFailed = !ModelSets::SetTriPackClaudeRequested(!ModelSets::IsTriPackClaudeRequested());
	}else if(gVrMenuPage == VR_MENU_PAGE_LIGHTING &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		const int step = direction*Max(1, repeatMagnitude);
		if(gVrLightingSelection == VR_LIGHTING_MODE){
			gDynamicLights = (gDynamicLights+3+direction)%3;
			SaveVrInteger("DynamicLights", gDynamicLights);
		}else if(gVrLightingSelection == VR_LIGHTING_INTENSITY){
			gDynamicLightIntensity = clamp(
				gDynamicLightIntensity+step*5, 25, 200);
			SaveVrInteger("DynamicLightIntensity",
				gDynamicLightIntensity);
		}else if(gVrLightingSelection == VR_LIGHTING_GLOW_INTENSITY){
			gDynamicLightGlowIntensity = clamp(
				gDynamicLightGlowIntensity+step*5, 25, 200);
			SaveVrInteger("DynamicLightGlowIntensity",
				gDynamicLightGlowIntensity);
		}else if(gVrLightingSelection == VR_LIGHTING_MAX_LIGHTS){
			gDynamicLightMax = clamp(gDynamicLightMax+direction*2,
				2, (int)rw::vulkan::MAX_POINT_LIGHTS);
			SaveVrInteger("DynamicLightMax", gDynamicLightMax);
		}else if(gVrLightingSelection == VR_LIGHTING_WORLD_SHADOWS){
			CShadows::SetRenderEnabled(!CShadows::IsRenderEnabled());
			SaveVrInteger("ShadowsEnabled",
				CShadows::IsRenderEnabled() ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_SUN_SHADOWS){
			gSunShadows = !gSunShadows;
			SaveVrInteger("SunShadows", gSunShadows);
		}else if(gVrLightingSelection == VR_LIGHTING_BUILDING_SHADOWS){
			if(gSunShadows){
				gBuildingShadows = !gBuildingShadows;
				SaveVrInteger("BuildingShadows", gBuildingShadows);
			}
		}else if(gVrLightingSelection == VR_LIGHTING_CAR_REFLECTIONS){
			gCarReflections = !gCarReflections;
			SaveVrInteger("CarReflections", gCarReflections);
		}else if(gVrLightingSelection ==
		         VR_LIGHTING_REFLECTION_INTENSITY){
			gCarReflectionIntensity = clamp(
				gCarReflectionIntensity+step*5, 10, 200);
			SaveVrInteger("CarReflectionIntensity",
				gCarReflectionIntensity);
		}else if(gVrLightingSelection == VR_LIGHTING_REFLECTION_SSR){
			gCarReflectionSsr = clamp(
				gCarReflectionSsr+step*5, 0, 150);
			SaveVrInteger("CarReflectionSsr", gCarReflectionSsr);
		}else if(gVrLightingSelection == VR_LIGHTING_SSR_DISTANCE){
			// 5..150 metres in fives, with 0 standing for no limit at
			// the top of the range.
			int linear = gCarReflectionSsrDistance == 0 ?
				155 : gCarReflectionSsrDistance;
			linear = clamp(linear+step*5, 5, 155);
			gCarReflectionSsrDistance = linear >= 155 ? 0 : linear;
			SaveVrInteger("CarReflectionSsrDistance",
				gCarReflectionSsrDistance);
		}else if(gVrLightingSelection == VR_LIGHTING_SSR_SCALE){
			static const int scales[] = { 1, 2, 4, 8 };
			int index = 0;
			for(int i = 0; i < (int)ARRAY_SIZE(scales); i++)
				if(scales[i] == gCarReflectionScale)
					index = i;
			index = (index+direction+(int)ARRAY_SIZE(scales))%
				(int)ARRAY_SIZE(scales);
			gCarReflectionScale = scales[index];
			SaveVrInteger("CarReflectionScale", gCarReflectionScale);
		}else if(gVrLightingSelection == VR_LIGHTING_WET_ROADS){
			gWetRoadPuddles = !gWetRoadPuddles;
			SaveVrInteger("WetRoadPuddles", gWetRoadPuddles);
		}else if(gVrLightingSelection == VR_LIGHTING_HDR_BLOOM){
			gHdrBloom = !gHdrBloom;
			SaveVrInteger("HdrBloom", gHdrBloom);
		}else if(gVrLightingSelection == VR_LIGHTING_GTAO){
#ifndef __ANDROID__
			gGtao = !gGtao;
			SaveVrInteger("Gtao", gGtao);
			rw::vulkan::setGtaoEnabled(gGtao != 0);
#endif
		}else if(gVrLightingSelection == VR_LIGHTING_COLOR){
			gViceCityColorEnabled = !gViceCityColorEnabled;
			SaveViceCityColor();
		}else if(gVrLightingSelection == VR_LIGHTING_FOG){
			gDistanceFog = !gDistanceFog;
			SaveVrInteger("DistanceFog", gDistanceFog ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_PARTICLES){
			WorldSession::renderParticles = !WorldSession::renderParticles;
			SaveVrInteger("RenderParticles", WorldSession::renderParticles ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_CLOUDS){
			WorldSession::renderClouds = !WorldSession::renderClouds;
			SaveVrInteger("RenderClouds", WorldSession::renderClouds ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_WORLD_CLOUDS){
			WorldSession::worldSpaceClouds = !WorldSession::worldSpaceClouds;
			SaveVrInteger("WorldSpaceClouds", WorldSession::worldSpaceClouds ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_CORONAS){
			WorldSession::renderCoronas = !WorldSession::renderCoronas;
			SaveVrInteger("RenderCoronas", WorldSession::renderCoronas ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_WEATHER_FX){
			WorldSession::renderWeatherFx = !WorldSession::renderWeatherFx;
			SaveVrInteger("RenderWeatherFx", WorldSession::renderWeatherFx ? 1 : 0);
		}else if(gVrLightingSelection == VR_LIGHTING_BACK){
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_WATER &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		const int step = direction*Max(1, repeatMagnitude);
		if(gVrWaterSelection == VR_WATER_ENABLED){
			gModernWater = !gModernWater;
			SaveVrInteger("ModernWater", gModernWater);
		}else if(gVrWaterSelection == VR_WATER_WAVES){
			gWaterWaves = clamp(gWaterWaves+step*5, 0, 200);
			SaveVrInteger("WaterWaves", gWaterWaves);
		}else if(gVrWaterSelection == VR_WATER_SPEED){
			gWaterSpeed = clamp(gWaterSpeed+step*5, 0, 200);
			SaveVrInteger("WaterSpeed", gWaterSpeed);
		}else if(gVrWaterSelection == VR_WATER_DISTORTION){
			gWaterDistortion = clamp(
				gWaterDistortion+step*5, 0, 200);
			SaveVrInteger("WaterDistortion", gWaterDistortion);
		}else if(gVrWaterSelection == VR_WATER_REFLECTION){
			gWaterReflection = clamp(
				gWaterReflection+step*5, 0, 200);
			SaveVrInteger("WaterReflection", gWaterReflection);
		}else if(gVrWaterSelection == VR_WATER_SHEEN){
			gWaterSheen = clamp(gWaterSheen+step*5, 0, 200);
			SaveVrInteger("WaterSheen", gWaterSheen);
		}else if(gVrWaterSelection == VR_WATER_GLINT){
			gWaterGlint = clamp(gWaterGlint+step*5, 0, 200);
			SaveVrInteger("WaterGlint", gWaterGlint);
		}else if(gVrWaterSelection == VR_WATER_SPARKS){
			gWaterSparks = clamp(gWaterSparks+step*5, 0, 200);
			SaveVrInteger("WaterSparks", gWaterSparks);
		}else if(gVrWaterSelection == VR_WATER_BACK){
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_TRAFFIC &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		switch(gVrTrafficSelection){
		case VR_TRAFFIC_PEDESTRIANS:
			gTrafficPedPercent = Min(Max(
				gTrafficPedPercent+direction*5, 0), 300);
			SaveVrInteger("PedTrafficPercent",
				gTrafficPedPercent);
			ApplyTrafficSettings();
			break;
		case VR_TRAFFIC_VEHICLES:
			gTrafficCarPercent = Min(Max(
				gTrafficCarPercent+direction*5, 0), 300);
			SaveVrInteger("CarTrafficPercent",
				gTrafficCarPercent);
			ApplyTrafficSettings();
			break;
		case VR_TRAFFIC_PHYSICS_DIRECTOR: {
			const int mode =
				(QuestPhysicsDirectorGetMode()+direction+
				 QUEST_PHYSICS_DIRECTOR_MODE_COUNT)%
				QUEST_PHYSICS_DIRECTOR_MODE_COUNT;
			QuestPhysicsDirectorSetMode(mode);
			SaveVrInteger("PhysicsDirectorMode", mode);
			break;
		}
		case VR_TRAFFIC_RAGDOLLS:
			OpenRagdollMenu();
			break;
		case VR_TRAFFIC_POLICE_EVASION_DECAY:
			WorldSession::singlePlayerHighStarEvasionDecay =
				!WorldSession::singlePlayerHighStarEvasionDecay;
			SaveVrInteger("SinglePlayerHighStarEvasionDecay",
				WorldSession::singlePlayerHighStarEvasionDecay ? 1 : 0);
			break;
		case VR_TRAFFIC_VEHICLE_DEFORMATION:
			OpenDeformationMenu();
			break;
		case VR_TRAFFIC_PHYSICS_PRESET: {
			const int preset =
				(QuestPhysicsDirectorGetPreset()+direction+
				 QUEST_PHYSICS_PRESET_COUNT)%
				QUEST_PHYSICS_PRESET_COUNT;
			QuestPhysicsDirectorSetPreset(preset);
			SaveVrInteger("PhysicsDirectorPreset", preset);
			break;
		}
		case VR_TRAFFIC_VISUAL_BUDGET: {
			const int mode =
				(QuestVehicleVisualBudgetGetMode()+direction+
				 QUEST_VEHICLE_VISUAL_MODE_COUNT)%
				QUEST_VEHICLE_VISUAL_MODE_COUNT;
			QuestVehicleVisualBudgetSetMode(mode);
			SaveVrInteger("VehicleVisualBudgetMode", mode);
			break;
		}
		case VR_TRAFFIC_DEFAULTS:
			gTrafficPedPercent = 100;
			gTrafficCarPercent = 100;
			QuestPhysicsDirectorSetMode(
				QUEST_PHYSICS_DIRECTOR_ADAPTIVE);
			QuestPhysicsDirectorSetPreset(
				QUEST_PHYSICS_PRESET_QUALITY);
			QuestVehicleVisualBudgetSetMode(
				QUEST_VEHICLE_VISUAL_STOCK);
			VehicleDeformation::SetVehicleDeformationEnabled(false);
			SaveVrInteger("VehicleDeformation", 0);
			WorldSession::singlePlayerHighStarEvasionDecay = false;
			SaveVrInteger("SinglePlayerHighStarEvasionDecay", 0);
			SaveVrInteger("PedTrafficPercent",
				gTrafficPedPercent);
			SaveVrInteger("CarTrafficPercent",
				gTrafficCarPercent);
			SaveVrInteger("PhysicsDirectorMode",
				QUEST_PHYSICS_DIRECTOR_ADAPTIVE);
			SaveVrInteger("PhysicsDirectorPreset",
				QUEST_PHYSICS_PRESET_QUALITY);
			SaveVrInteger("VehicleVisualBudgetMode",
				QUEST_VEHICLE_VISUAL_STOCK);
			ApplyTrafficSettings();
			break;
		case VR_TRAFFIC_BACK:
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			break;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_RAGDOLL &&
	         (positivePulse || decreasePulse)){
		AdjustRagdollMenuValue(decreasePulse ? -1 : 1);
	}else if(gVrMenuPage == VR_MENU_PAGE_DEFORMATION &&
	         (positivePulse || decreasePulse)){
		AdjustDeformationMenuValue(decreasePulse ? -1 : 1);
	} else {
		return false;
	}
	return true;
}

} // namespace androidgame
