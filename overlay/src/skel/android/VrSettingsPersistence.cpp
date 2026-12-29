// VR settings INI persistence, HUD presets, and wrist panel storage.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "VrSettingsStore.h"
#include "World.h"
#include "WorldSession.h"
#include "Vehicle.h"
#include "QuestProfiler.h"
#include "PhysicsDirector.h"
#include "VehicleVisualDirector.h"
#include "OculusVR.h"
#include "QuestAudio.h"
#include "QuestHrtf.h"
#include "VrComfortPresets.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "StandaloneDeviceProfile.h"
#include "ReleaseUpdateCheck.h"
#include "VehicleDeformation.h"
#include "xr_vulkan_session.h"
#include "IniFile.h"
#include "Population.h"
#include "CarCtrl.h"
#include "QuestTrafficVisibility.h"
#include "vulkan/rwvk.h"
#include "Frontend.h"
#include "Renderer.h"
#include "Shadows.h"
#include "VrRagdoll.h"
#include "VrWorldLod.h"
#include "PlayerPed.h"

namespace androidgame {

const char *
WristContextKey(int panel, int context)
{
	static char key[64];
	snprintf(key, sizeof(key), "Wrist%s%sCustom",
		kWristPanelKey[panel], kWristContextKey[context]);
	return key;
}

// Where the player is right now, which decides the placement in use.
int
ActiveWristContext(void)
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(vehicle == nil || OculusVR::IsQuestTrainInterior())
		return WRIST_CONTEXT_DEFAULT;
	return vehicle->IsBike() ? WRIST_CONTEXT_BIKE : WRIST_CONTEXT_CAR;
}

// ...and the one whose values apply. Every context carries a usable
// placement of its own, so the active one is always the one that counts.
int
ResolvedWristContext(int panel)
{
	(void)panel;
	return ActiveWristContext();
}

// The vehicle slots already hold the shipped dashboard layout, so claiming one
// only records that the player has started editing it.
void
OwnWristContext(int panel, int context)
{
	if(context == WRIST_CONTEXT_DEFAULT)
		return;
	gWristContextOwned[panel][context] = true;
}

void
ApplyTrafficSettings(void)
{
	CIniFile::PedNumberMultiplier =
		QuestTrafficVisibility::PedMultiplierFromPercent(gTrafficPedPercent);
	CIniFile::CarNumberMultiplier =
		QuestTrafficVisibility::CarMultiplierFromPercent(gTrafficCarPercent);
	CPopulation::MaxNumberOfPedsInUse =
		QuestTrafficVisibility::MaxPedsFromPercent(gTrafficPedPercent);
	CCarCtrl::MaxNumberOfCarsInUse =
		QuestTrafficVisibility::MaxCarsFromPercent(gTrafficCarPercent);
}

void
LoadRagdollSettings(void)
{
	gRagdolls = GetPrivateProfileIntA("VR", "Ragdolls", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	VrRagdoll::SetEnabled(gRagdolls);
	VrRagdoll::SetBrakePercent(GetPrivateProfileIntA("VR",
		"RagdollBrakePercent", 200, ".\\vr_settings.ini"));
	VrRagdoll::SetGripPercent(GetPrivateProfileIntA("VR",
		"RagdollGripPercent", 150, ".\\vr_settings.ini"));
	VrRagdoll::SetShotPercent(GetPrivateProfileIntA("VR",
		"RagdollShotPercent", 100, ".\\vr_settings.ini"));
	VrRagdoll::SetWeightPercent(GetPrivateProfileIntA("VR",
		"RagdollWeightPercent", 200, ".\\vr_settings.ini"));
}

void
LoadVehicleDeformationSettings(void)
{
	VehicleDeformation::SetStrengthPercent(GetPrivateProfileIntA("VR",
		"VehicleDeformationStrengthPercent", 100, ".\\vr_settings.ini"));
	VehicleDeformation::SetRadiusPercent(GetPrivateProfileIntA("VR",
		"VehicleDeformationRadiusPercent", 100, ".\\vr_settings.ini"));
	VehicleDeformation::SetMaxDentCentimeters(GetPrivateProfileIntA("VR",
		"VehicleDeformationMaxDentCm", 32, ".\\vr_settings.ini"));
	VehicleDeformation::SetThresholdPercent(GetPrivateProfileIntA("VR",
		"VehicleDeformationThresholdPercent", 100, ".\\vr_settings.ini"));
	VehicleDeformation::SetVehicleDeformationEnabled(GetPrivateProfileIntA("VR",
		"VehicleDeformation", 0, ".\\vr_settings.ini") != 0);
}

void
LoadVrSettings(void)
{
	if(gVrSettingsLoaded){
		// Unlike the legacy INI read, this absolute-path read remains retryable
		// if the game-data root was not ready during the first settings query.
		LoadPersistentCutsceneModeSettings();
		return;
	}
	if(const char *cfgRoot = platform::configurationRoot()){
		if(cfgRoot[0] && !VrSettingsStore::Global().IsInitialized()){
			VrSettingsStore::Store::MigrationReport mig{};
			VrSettingsStore::Global().Initialize(cfgRoot, &mig);
			if(mig.migrated){
				__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
					"[VrSettingsStore] migrated legacy settings (vr=%d radio=%d anchors=%d modes=%d)",
					mig.importedVrSettingsKeys, mig.importedRadioBoardKeys,
					mig.importedCutsceneAnchors, mig.importedPersistentModes);
			}
		}
	}
	gViceCityColorEnabled =
		GetPrivateProfileIntA("VR", "ColorFilter",
			GetPrivateProfileIntA("VR", "ViceCityColor", 1,
				".\\vr_settings.ini"),
			".\\vr_settings.ini") != 0;
	const bool xr2Gen1Default =
		StandaloneDeviceProfile::IsCurrentAndroidPico4OrQuest2();
	gGenerateMipmaps = GetPrivateProfileIntA("VR", "GenerateMipmaps",
		xr2Gen1Default ? 0 : 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gPs2AlphaTest = GetPrivateProfileIntA("VR", "Ps2AlphaTest", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gLodFadeTransitions = GetPrivateProfileIntA("VR", "LodFadeTransitions", 0, ".\\vr_settings.ini") != 0;
	gFxaaIntegerStencil = GetPrivateProfileIntA("VR", "FxaaIntegerStencil",
		xr2Gen1Default ? 1 : 0, ".\\vr_settings.ini") != 0;
	gWorldLodMode = WorldLodPolicy::ClampMode(GetPrivateProfileIntA("VR", "WorldLodMode",
		xr2Gen1Default ? WorldLodPolicy::Aggressive : WorldLodPolicy::On,
		".\\vr_settings.ini"));
	gOpaqueOrderExperiment = GetPrivateProfileIntA("VR", "OpaqueOrderExperiment",
		xr2Gen1Default ? 1 : 0, ".\\vr_settings.ini") != 0;
	gWorldOcclusion = GetPrivateProfileIntA("VR", "WorldOcclusion", 1, ".\\vr_settings.ini") != 0;
	gWorldBackface = GetPrivateProfileIntA("VR", "WorldBackface", 1, ".\\vr_settings.ini") != 0;
	gStaticInstances = GetPrivateProfileIntA("VR", "StaticInstances", 1, ".\\vr_settings.ini") != 0;
	gStaticSubmissionCache = GetPrivateProfileIntA("VR", "StaticSubmissionCache", 1, ".\\vr_settings.ini") != 0;
	gStaticMeshCull = GetPrivateProfileIntA("VR", "StaticMeshCull", 1, ".\\vr_settings.ini") != 0;
	gStaticArrayBatch = GetPrivateProfileIntA("VR", "StaticArrayBatch", 1, ".\\vr_settings.ini") != 0;
	gCrossArrayBatch = GetPrivateProfileIntA("VR", "CrossArrayBatch", 1, ".\\vr_settings.ini") != 0;
	gOpaqueMeshBatch = GetPrivateProfileIntA("VR", "OpaqueMeshBatch", 1, ".\\vr_settings.ini") != 0;
	gMaskedAlphaPassSkip = GetPrivateProfileIntA("VR", "MaskedAlphaPassSkip", 1, ".\\vr_settings.ini") != 0;
	gClassicFoliageCutout = GetPrivateProfileIntA("VR", "ClassicFoliageCutout",
		xr2Gen1Default ? 1 : 0, ".\\vr_settings.ini") != 0;
	gFoveationLevel = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"FoveationLevel",
#ifdef __ANDROID__
		xrvk::FOVEATION_LEVEL_MEDIUM,
#else
		xrvk::FOVEATION_LEVEL_OFF,
#endif
		".\\vr_settings.ini"), 0, xrvk::FOVEATION_LEVEL_COUNT - 1);
	xrvk::setFoveationLevel(gFoveationLevel);
	gSpaceWarp = GetPrivateProfileIntA("VR", "SpaceWarp", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setSpaceWarpEnabled(gSpaceWarp != 0);
	gEyeTrackedFoveation = GetPrivateProfileIntA("VR", "EyeTrackedFoveation", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setEyeTrackedFoveationEnabled(gEyeTrackedFoveation != 0);
	gCompositorSharpening = clamp((int)(int32)GetPrivateProfileIntA("VR", "CompositorSharpening",
		xrvk::COMPOSITOR_SHARPENING_NORMAL, ".\\vr_settings.ini"), 0, xrvk::COMPOSITOR_SHARPENING_COUNT - 1);
	xrvk::setCompositorSharpeningMode(gCompositorSharpening);
	gCurvedTheater = GetPrivateProfileIntA("VR", "CurvedTheater", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setCurvedTheaterEnabled(gCurvedTheater != 0);
	gVisibilityMask = GetPrivateProfileIntA("VR", "VisibilityMask", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setVisibilityMaskEnabled(gVisibilityMask != 0);
	gDepthLayerSubmit = GetPrivateProfileIntA("VR", "DepthLayerSubmit", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setDepthLayerEnabled(gDepthLayerSubmit != 0);
	gOpaqueWorldAlphaFastPath = GetPrivateProfileIntA("VR",
		"OpaqueWorldAlphaFastPath", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gDynamicLights = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLights", 0, ".\\vr_settings.ini"), 0, 2);
	gDynamicLightIntensity = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLightIntensity", 100, ".\\vr_settings.ini"), 25, 200);
	gDynamicLightGlowIntensity = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLightGlowIntensity", 100, ".\\vr_settings.ini"), 25, 200);
	gDynamicLightMax = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLightMax", 4, ".\\vr_settings.ini"), 2,
		(int)rw::vulkan::MAX_POINT_LIGHTS) & ~1;
#ifdef __ANDROID__
	gSunShadows = GetPrivateProfileIntA("VR", "SunShadows", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gBuildingShadows = GetPrivateProfileIntA("VR", "BuildingShadows", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gWetRoadPuddles = GetPrivateProfileIntA("VR", "WetRoadPuddles", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gMaxAnisotropy = GetPrivateProfileIntA("VR", "MaxAnisotropy", 4,
		".\\vr_settings.ini");
#else
	gSunShadows = GetPrivateProfileIntA("VR", "SunShadows", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gBuildingShadows = GetPrivateProfileIntA("VR", "BuildingShadows", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gWetRoadPuddles = GetPrivateProfileIntA("VR", "WetRoadPuddles", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gMaxAnisotropy = GetPrivateProfileIntA("VR", "MaxAnisotropy", 16,
		".\\vr_settings.ini");
#endif
	if(gMaxAnisotropy != 1 && gMaxAnisotropy != 4 &&
	   gMaxAnisotropy != 8 && gMaxAnisotropy != 16)
		gMaxAnisotropy = gMaxAnisotropy >= 12 ? 16 :
			gMaxAnisotropy >= 6 ? 8 :
			gMaxAnisotropy >= 2 ? 4 : 1;
	gHdrBloom = GetPrivateProfileIntA("VR", "HdrBloom", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gLateLatch = GetPrivateProfileIntA("VR", "LateLatch", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setLateLatchEnabled(gLateLatch != 0);
	gDynamicResolution = GetPrivateProfileIntA("VR", "DynamicResolution", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setDynamicResolutionEnabled(gDynamicResolution != 0);
	gPdaCompositorLayer = GetPrivateProfileIntA("VR", "PdaCompositorLayer", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setPdaCompositorLayerEnabled(gPdaCompositorLayer != 0);
#ifdef __ANDROID__
	gGtao = 0;
#else
	gGtao = GetPrivateProfileIntA("VR", "Gtao", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
#endif
	rw::vulkan::setGtaoEnabled(gGtao != 0);
	gRcasSharpening = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"RcasSharpening", 0, ".\\vr_settings.ini"), 0, 100);
	gNeoEffects=GetPrivateProfileIntA("VR","XboxNeoEffects",1,".\\vr_settings.ini")!=0;
	gNeoDroplets=GetPrivateProfileIntA("VR","XboxNeoDroplets",0,".\\vr_settings.ini")!=0;
	gCarReflections = GetPrivateProfileIntA("VR", "CarReflections", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gCarReflectionIntensity = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CarReflectionIntensity", 100, ".\\vr_settings.ini"), 10, 200);
	gCarReflectionSsr = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CarReflectionSsr", 100, ".\\vr_settings.ini"), 0, 150);
	gCarReflectionScale = GetPrivateProfileIntA("VR",
		"CarReflectionScale", 1, ".\\vr_settings.ini");
	if(gCarReflectionScale != 1 && gCarReflectionScale != 2 &&
	   gCarReflectionScale != 4 && gCarReflectionScale != 8)
		gCarReflectionScale = 4;
	gCarReflectionSsrDistance = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CarReflectionSsrDistance", 0, ".\\vr_settings.ini"), 0, 150);
	if(gCarReflectionSsrDistance != 0 && gCarReflectionSsrDistance < 5)
		gCarReflectionSsrDistance = 5;
	gModernWater = GetPrivateProfileIntA("VR", "ModernWater", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gWaterWaves = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterWaves", 100, ".\\vr_settings.ini"), 0, 200);
	gWaterSpeed = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterSpeed", 80, ".\\vr_settings.ini"), 0, 200);
	gWaterDistortion = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterDistortion", 55, ".\\vr_settings.ini"), 0, 200);
	gWaterReflection = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterReflection", 80, ".\\vr_settings.ini"), 0, 200);
	gWaterSheen = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterSheen", 100, ".\\vr_settings.ini"), 0, 200);
	gWaterGlint = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterGlint", 100, ".\\vr_settings.ini"), 0, 200);
	gWaterSparks = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterSparks", 100, ".\\vr_settings.ini"), 0, 200);
	gRenderDiagnostics = GetPrivateProfileIntA("VR",
		"RenderDiagnostics", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gFoliageSoftness = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"FoliageSoftness", 0, ".\\vr_settings.ini"), 0, 3);
	gCutsceneMode = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CutsceneMode", 1, ".\\vr_settings.ini"), 0, 1);
	gHandTrackingInput = GetPrivateProfileIntA("VR",
		"HandTrackingInput", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setHandTrackingInputEnabled(gHandTrackingInput != 0);
	// These Android-specific settings live in gameDataRoot-backed files,
	// rather than relying on a possibly relative process working directory.
	LoadPersistentCutsceneModeSettings();
	LoadPersistentBodyIKSettings();
	// Remembered across launches so a build handed over for testing can
	// come up already showing it. Off for everyone else.
	gProfilerDisplayMode = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"ShowProfiler", 0, ".\\vr_settings.ini"), 0, 3);
	QuestProfilerSetDisplayMode(gProfilerDisplayMode);
	QuestProfilerSetEnabled(GetPrivateProfileIntA("VR", "ActivePerformanceProfiling", 0, ".\\vr_settings.ini") != 0);
	gSpatialAaMode = GetPrivateProfileIntA("VR", "AntiAliasing",
		xr2Gen1Default ? 0 : 1, ".\\vr_settings.ini") != 0;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	gQuestQuickTestStart =
		GetPrivateProfileIntA("VR", "QuickTestStart", 0,
			".\\vr_settings.ini") != 0;
#endif
	{
		const auto &scales = xrvk::kRenderScalePresets;
		const int savedScale = GetPrivateProfileIntA("VR", "RenderScalePercent",
			100, ".\\vr_settings.ini");
		int best = 0;
		for(int i = 1; i < (int)ARRAY_SIZE(scales); i++)
			if(Abs(scales[i]-savedScale) < Abs(scales[best]-savedScale))
				best = i;
	gQuestRenderScalePercent = scales[best];
	}
	// Temporal AA is intentionally unavailable until its stereo instability is
	// solved. Preserve an exact native fallback instead of letting an old INI
	// silently reactivate an eye-straining mode.
	gQuestSgsrMode = rw::vulkan::SGSR_OFF;
	SaveVrInteger("Sgsr2Mode", gQuestSgsrMode);
	gQuestMsaaSamples = GetPrivateProfileIntA("VR", "MsaaSamples", 1,
		".\\vr_settings.ini");
	// Off, 2x or 4x and nothing else: the swapchain is built from
	// this and an ini carrying anything else has to land somewhere.
	gQuestMsaaSamples = gQuestMsaaSamples >= 4 ? 4 :
		gQuestMsaaSamples >= 2 ? 2 : 1;
	{
		// Migrate the old boolean without rewriting it. OFF remains the exact
		// original full-360 render path; AUTHORED is the recommended default.
		const int legacyOcclusion = GetPrivateProfileIntA("VR",
			"OcclusionCulling", 1, ".\\vr_settings.ini") != 0 ?
			VR_OCCLUSION_CULLING_AUTHORED : VR_OCCLUSION_CULLING_OFF;
		// V2 adds a correctness-first STEREO SAFE mode before the two authored
		// experimental modes. Do not reinterpret the old value 2 (AGGRESSIVE) as
		// a new experimental mode after an update; migrate everyone to SAFE/OFF.
		const int defaultOcclusion =
			xr2Gen1Default && legacyOcclusion != VR_OCCLUSION_CULLING_OFF ?
			(int)VR_OCCLUSION_CULLING_AGGRESSIVE : legacyOcclusion;
		gOcclusionCullingMode = Min(Max(GetPrivateProfileIntA("VR",
			"OcclusionCullingModeV2", defaultOcclusion, ".\\vr_settings.ini"),
			(int)VR_OCCLUSION_CULLING_OFF),
			(int)VR_OCCLUSION_CULLING_MODE_COUNT-1);
		CRenderer::SetVrOcclusionCullingMode(gOcclusionCullingMode);
	}
	CShadows::SetRenderEnabled(GetPrivateProfileIntA("VR", "ShadowsEnabled",
		1, ".\\vr_settings.ini") != 0);
	gWristPanelOn[WRIST_PANEL_MAP] = GetPrivateProfileIntA("VR",
		"WristRadar", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_MAP] = GetPrivateProfileIntA("VR",
		"WristRadarUnderside", 1, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_MAP] = GetPrivateProfileIntA("VR",
		"WristRadarHand", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelOn[WRIST_PANEL_STATUS] = GetPrivateProfileIntA("VR",
		"WristStatus", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_STATUS] = GetPrivateProfileIntA("VR",
		"WristStatusUnderside", 1, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_STATUS] = GetPrivateProfileIntA("VR",
		"WristStatusHand", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelOn[WRIST_PANEL_AMMO] = GetPrivateProfileIntA("VR",
		"WristAmmo", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_AMMO] = GetPrivateProfileIntA("VR",
		"WristAmmoUnderside", 0, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_AMMO] = GetPrivateProfileIntA("VR",
		"WristAmmoHand", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelOn[WRIST_PANEL_CLOCK] = GetPrivateProfileIntA("VR",
		"WristClock", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_CLOCK] = GetPrivateProfileIntA("VR",
		"WristClockUnderside", 0, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_CLOCK] = GetPrivateProfileIntA("VR",
		"WristClockHand", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelGaze = GetPrivateProfileIntA("VR",
		"WristPanelGazeReveal", 1, ".\\vr_settings.ini") != 0;
	gWristPanelGazeRangeCm = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WristPanelGazeRangeCm", 60, ".\\vr_settings.ini"), 20, 200);
	gWristPanelsInVehicle = GetPrivateProfileIntA("VR",
		"WristPanelsInVehicle", 1, ".\\vr_settings.ini") != 0;
	static const char *const fieldNames[7] = {
		"Along", "Across", "Lift", "Pitch", "Yaw", "Roll", "Size"
	};
	static const int fieldLimit[7][2] = {
		{ -300, 300 }, { -300, 300 }, { -300, 300 },
		{ -1800, 1800 }, { -1800, 1800 }, { -1800, 1800 }, { 40, 250 }
	};
	for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
		for(int context = 0; context < WRIST_CONTEXT_COUNT; context++){
			gWristContextOwned[panel][context] =
				context == WRIST_CONTEXT_DEFAULT ||
				GetPrivateProfileIntA("VR",
					WristContextKey(panel, context),
					0, ".\\vr_settings.ini") != 0;
			for(int side = 0; side < WRIST_SIDE_COUNT; side++){
				const WristPlacement &shipped = kWristDefault[panel][side];
				const int slot = WRIST_SLOT(context, side);
				// A vehicle context that has never been edited reads back the
				// on-foot values, so switching to it shows what is on screen.
				const WristPlacement &dashboard =
					kVehicleHudDefault[context == WRIST_CONTEXT_BIKE ?
						1 : 0][panel];
				int *field[7] = {
					&gWristAlong[panel][slot], &gWristAcross[panel][slot],
					&gWristLift[panel][slot], &gWristPitch[panel][slot],
					&gWristYaw[panel][slot], &gWristRoll[panel][slot],
					&gWristSize[panel][slot]
				};
				const int shippedValue[7] = {
					shipped.along, shipped.across, shipped.lift,
					shipped.pitch, shipped.yaw, shipped.roll, shipped.size
				};
				const int dashboardValue[7] = {
					dashboard.along, dashboard.across, dashboard.lift,
					dashboard.pitch, dashboard.yaw, dashboard.roll,
					dashboard.size
				};
				for(int item = 0; item < 7; item++){
					char key[64];
					snprintf(key, sizeof(key), "Wrist%s%s%s%s",
						kWristPanelKey[panel],
						kWristContextKey[context],
						side == WRIST_SIDE_INNER ? "Inner" : "Outer",
						fieldNames[item]);
					const int fallback =
						context == WRIST_CONTEXT_DEFAULT ?
							shippedValue[item] : dashboardValue[item];
					// A vehicle context nobody has edited takes the
					// shipped dashboard layout, ignoring whatever an
					// older build left in the file for it.
					const int loaded =
						context != WRIST_CONTEXT_DEFAULT &&
						!gWristContextOwned[panel][context] ?
							fallback : (int)(int32)
							GetPrivateProfileIntA("VR", key,
								fallback, ".\\vr_settings.ini");
					*field[item] = Min(Max(loaded,
						fieldLimit[item][0]), fieldLimit[item][1]);
				}
			}
		}
	if(GetPrivateProfileIntA("VR", "VehicleHudAnchorVersion", 0,
	     ".\\vr_settings.ini") < VEHICLE_HUD_ANCHOR_VERSION){
		// Those values were authored around a panel that rode the hand and
		// can leave the dashboard one behind or below the driver. Only the
		// vehicle contexts are touched; on-foot calibration is kept.
		for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
			for(int context = WRIST_CONTEXT_CAR;
			    context < WRIST_CONTEXT_COUNT; context++){
				const WristPlacement &dashboard =
					kVehicleHudDefault[
						context == WRIST_CONTEXT_BIKE ? 1 : 0][panel];
				gWristContextOwned[panel][context] = false;
				for(int side = 0; side < WRIST_SIDE_COUNT; side++){
					const int slot = WRIST_SLOT(context, side);
					gWristAlong[panel][slot] = dashboard.along;
					gWristAcross[panel][slot] = dashboard.across;
					gWristLift[panel][slot] = dashboard.lift;
					gWristPitch[panel][slot] = 0;
					gWristYaw[panel][slot] = 0;
					gWristRoll[panel][slot] = 0;
					gWristSize[panel][slot] = dashboard.size;
				}
			}
		SaveWristPanels();
		SaveVrInteger("VehicleHudAnchorVersion",
			VEHICLE_HUD_ANCHOR_VERSION);
	}
	if(GetPrivateProfileIntA("VR", "WristHudLayoutVersion", 0,
	     ".\\vr_settings.ini") < WRIST_HUD_LAYOUT_VERSION){
		// Upgrade on-foot wrist defaults to the updated forearm-cleared
		// layout so existing configs do not keep panels clipping into hands.
		for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
			for(int side = 0; side < WRIST_SIDE_COUNT; side++){
				const WristPlacement &shipped = kWristDefault[panel][side];
				const int slot = WRIST_SLOT(WRIST_CONTEXT_DEFAULT, side);
				gWristAlong[panel][slot] = shipped.along;
				gWristAcross[panel][slot] = shipped.across;
				gWristLift[panel][slot] = shipped.lift;
				gWristPitch[panel][slot] = shipped.pitch;
				gWristYaw[panel][slot] = shipped.yaw;
				gWristRoll[panel][slot] = shipped.roll;
				gWristSize[panel][slot] = shipped.size;
			}
		SaveWristPanels();
		SaveVrInteger("WristHudLayoutVersion",
			WRIST_HUD_LAYOUT_VERSION);
	}
	// The arms carry the interface out of the box. Both corner panels belong
	// to the CLASSIC preset, which is one row away on the HUD page.
	gDistanceFog = GetPrivateProfileIntA("VR", "DistanceFog", 1,
		".\\vr_settings.ini") != 0;
	static const char *const ammoColourKey[3] = {
		"AmmoColourRed", "AmmoColourGreen", "AmmoColourBlue"
	};
	static const int ammoColourDefault[3] = { 90, 235, 120 };
	for(int channel = 0; channel < 3; channel++)
		gAmmoColour[channel] = Min(Max(GetPrivateProfileIntA("VR",
			ammoColourKey[channel], ammoColourDefault[channel],
			".\\vr_settings.ini"), 0), 255);
	gHudWeaponPanel = GetPrivateProfileIntA("VR", "HudWeaponPanel", 0,
		".\\vr_settings.ini") != 0;
	gHudClock = GetPrivateProfileIntA("VR", "HudClock", 0,
		".\\vr_settings.ini") != 0;
	for(auto &notification : gHudNotifications)
		notification.enabled = GetPrivateProfileIntA("VR", notification.key, 1,
			".\\vr_settings.ini") != 0;
	gGameplayHudEnabled =
		GetPrivateProfileIntA("VR", "GameplayHud", 1,
			".\\vr_settings.ini") != 0;
	gHudWidthPercent = Min(Max(GetPrivateProfileIntA("VR",
		"HudWidthPercent", 100, ".\\vr_settings.ini"), 50), 200);
	gHudScalePercent = Min(Max(GetPrivateProfileIntA("VR",
		"HudScalePercent", 130, ".\\vr_settings.ini"), 50), 200);
	// Win32-style profile reads return an unsigned value. Cast back to signed
	// before clamping so a saved negative offset cannot become +100.
	gHudOffsetXCm = Min(Max((int)(int32)GetPrivateProfileIntA("VR",
		"HudOffsetXCm", 0, ".\\vr_settings.ini"), -100), 100);
	gHudOffsetYCm = Min(Max((int)(int32)GetPrivateProfileIntA("VR",
		"HudOffsetYCm", 0, ".\\vr_settings.ini"), -100), 100);
	gQuestMovementOrientation = Min(Max(GetPrivateProfileIntA("VR",
		"MovementOrientation", QUEST_MOVEMENT_ORIENTATION_HEAD,
		".\\vr_settings.ini"),
		(int)QUEST_MOVEMENT_ORIENTATION_BODY),
		(int)QUEST_MOVEMENT_ORIENTATION_COUNT-1);
	gQuestHeadBobbing = GetPrivateProfileIntA("VR", "HeadBobbing", 0,
		".\\vr_settings.ini") != 0;
	const int defaultRefreshRateHz =
		StandaloneDeviceProfile::CurrentAndroidDefaultRefreshRateHz();
	gQuestRefreshRateHz = Min(Max(GetPrivateProfileIntA("VR",
		"RefreshRate", defaultRefreshRateHz, ".\\vr_settings.ini"), 60), 144);
	androidgame::SetPreferredRefreshRate(gQuestRefreshRateHz);
	const int persistedCpuPerformanceMode = GetPrivateProfileIntA("VR",
		"CpuPerformanceMode", QUEST_CPU_PERFORMANCE_SUSTAINED,
		".\\vr_settings.ini");
	// Boost is deliberately session-only. Old test builds may have persisted
	// value 2; treat that as Auto rather than re-entering Boost on startup.
	gQuestCpuPerformanceSavedMode =
		persistedCpuPerformanceMode >= QUEST_CPU_PERFORMANCE_AUTO &&
		persistedCpuPerformanceMode <= QUEST_CPU_PERFORMANCE_SUSTAINED ?
		persistedCpuPerformanceMode : QUEST_CPU_PERFORMANCE_SUSTAINED;
	gQuestCpuPerformanceMode = gQuestCpuPerformanceSavedMode;
	xrvk::setPerformanceMode(gQuestCpuPerformanceMode);
	gQuestGpuPerformanceMode = Min(Max(GetPrivateProfileIntA("VR",
		"GpuPerformanceMode", QUEST_CPU_PERFORMANCE_SUSTAINED,
		".\\vr_settings.ini"), (int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_BOOST);
	xrvk::setGpuPerformanceMode(gQuestGpuPerformanceMode);
	gQuestTurnMode = Min(Max(GetPrivateProfileIntA("VR", "TurnMode",
		QUEST_TURN_SMOOTH, ".\\vr_settings.ini"),
		(int)QUEST_TURN_SMOOTH), (int)QUEST_TURN_MODE_COUNT-1);
	gQuestTurnSensitivityPercent = Min(Max(GetPrivateProfileIntA("VR",
		"TurnSensitivityPercent", 100, ".\\vr_settings.ini"), 25), 300);
	gQuestHeadSteeringSensitivityPercent = Min(Max(
		GetPrivateProfileIntA("VR", "HeadSteeringSensitivityPercent",
			50, ".\\vr_settings.ini"), 25), 300);
	gQuestSnapTurnAngleDegrees = Min(Max(GetPrivateProfileIntA("VR",
		"SnapTurnAngleDegrees", 30, ".\\vr_settings.ini"), 15), 90);
	gVrComfortPreset = int(VrComfortPresets::ClampPreset(GetPrivateProfileIntA("VR",
		"ComfortPreset", int(VrComfortPresets::COMFORT_PRESET_STANDARD),
		".\\vr_settings.ini")));
	gComfortVignette = GetPrivateProfileIntA("VR", "ComfortVignette", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gComfortVignetteStrength = VrComfortVignette::ClampStrengthPercent(
		(int)(int32)GetPrivateProfileIntA("VR", "ComfortVignetteStrength",
			VrComfortVignette::kDefaultStrengthPercent, ".\\vr_settings.ini"));
	gSeatedMode = GetPrivateProfileIntA("VR", "SeatedMode", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gSeatedHeightOffsetCm = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"SeatedHeightOffsetCm", 0, ".\\vr_settings.ini"), -40, 60);
	gPhysicalCrouch = GetPrivateProfileIntA("VR", "PhysicalCrouch", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gTeleportLocomotion = GetPrivateProfileIntA("VR", "TeleportLocomotion", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gVrOnboardingDone = GetPrivateProfileIntA("VR", "OnboardingDone", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gVirtualStock = GetPrivateProfileIntA("VR", "VirtualStock", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gAimSmoothing = GetPrivateProfileIntA("VR", "AimSmoothing", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gStickDeadzonePercent = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"StickDeadzonePercent", VrStickResponse::kDefaultDeadzonePercent,
		".\\vr_settings.ini"),
		VrStickResponse::kMinDeadzonePercent,
		VrStickResponse::kMaxDeadzonePercent);
	gStickResponseCurvePercent = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"StickResponseCurvePercent", VrStickResponse::kDefaultCurvePercent,
		".\\vr_settings.ini"),
		VrStickResponse::kMinCurvePercent,
		VrStickResponse::kMaxCurvePercent);
	gSouthpawMode = GetPrivateProfileIntA("VR", "SouthpawMode", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gHapticStrengthPercent = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"HapticStrengthPercent", 100, ".\\vr_settings.ini"), 0, 200);
	gDrivingGripToggle = GetPrivateProfileIntA("VR", "DrivingGripToggle", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gForegripToggle = GetPrivateProfileIntA("VR", "ForegripToggle", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gVehicleRemapping = GetPrivateProfileIntA("VR", "VehicleRemapping", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	{
		const int hrtfProf = GetPrivateProfileIntA("VR", "HrtfHeadProfile",
			int(QuestHrtfProfiles::HRTF_PROFILE_KEMAR), ".\\vr_settings.ini");
		const auto clampedHrtf = QuestHrtfProfiles::ClampProfile(hrtfProf);
		if(clampedHrtf == QuestHrtfProfiles::HRTF_PROFILE_CUSTOM){
			const char *storage = platform::storageRoot();
			if(storage && storage[0]){
				const std::string hrirPath = std::string(storage) + "/custom_hrtf.hrir";
				QuestHrtf::LoadCustomTable(hrirPath.c_str());
			}
		}
		QuestHrtf::SetHeadProfile(clampedHrtf);
		const bool dash3d = GetPrivateProfileIntA("VR", "DashboardRadio3D", 1, ".\\vr_settings.ini") != 0;
		QuestAudio::SetDashboardRadio3DEnabled(dash3d);
	}
	const int defaultPedPercent = 100;
	const int defaultCarPercent = 100;
	gTrafficPedPercent = Min(Max(GetPrivateProfileIntA("VR",
		"PedTrafficPercent", defaultPedPercent,
		".\\vr_settings.ini"), 0), 300);
	gTrafficCarPercent = Min(Max(GetPrivateProfileIntA("VR",
		"CarTrafficPercent", defaultCarPercent,
		".\\vr_settings.ini"), 0), 300);
	LoadRagdollSettings();
	LoadVehicleDeformationSettings();
	QuestPhysicsDirectorSetMode(Min(Max(GetPrivateProfileIntA("VR",
		"PhysicsDirectorMode", QUEST_PHYSICS_DIRECTOR_ADAPTIVE,
		".\\vr_settings.ini"),
		(int)QUEST_PHYSICS_DIRECTOR_OFF),
		(int)QUEST_PHYSICS_DIRECTOR_MODE_COUNT-1));
	QuestPhysicsDirectorSetPreset(Min(Max(GetPrivateProfileIntA("VR",
		"PhysicsDirectorPreset", QUEST_PHYSICS_PRESET_QUALITY,
		".\\vr_settings.ini"),
		(int)QUEST_PHYSICS_PRESET_QUALITY),
		(int)QUEST_PHYSICS_PRESET_COUNT-1));
	QuestVehicleVisualBudgetSetMode(Min(Max(GetPrivateProfileIntA("VR",
		"VehicleVisualBudgetMode", QUEST_VEHICLE_VISUAL_STOCK,
		".\\vr_settings.ini"),
		(int)QUEST_VEHICLE_VISUAL_STOCK),
		(int)QUEST_VEHICLE_VISUAL_MODE_COUNT-1));
	WorldSession::singlePlayerHighStarEvasionDecay = GetPrivateProfileIntA("VR",
		"SinglePlayerHighStarEvasionDecay", 0, ".\\vr_settings.ini") != 0;
	WorldSession::singlePlayerAutoUnflipCar = GetPrivateProfileIntA("VR",
		"SinglePlayerAutoUnflipCar", 0, ".\\vr_settings.ini") != 0;
	WorldSession::comfortCurbDragRecovery = GetPrivateProfileIntA("VR",
		"ComfortCurbDragRecovery", 1, ".\\vr_settings.ini") != 0;
	WorldSession::renderParticles = GetPrivateProfileIntA("VR",
		"RenderParticles", 1, ".\\vr_settings.ini") != 0;
	WorldSession::renderClouds = GetPrivateProfileIntA("VR",
		"RenderClouds", 1, ".\\vr_settings.ini") != 0;
	WorldSession::worldSpaceClouds = GetPrivateProfileIntA("VR",
		"WorldSpaceClouds", 1, ".\\vr_settings.ini") != 0;
	WorldSession::renderCoronas = GetPrivateProfileIntA("VR",
		"RenderCoronas", 1, ".\\vr_settings.ini") != 0;
	WorldSession::renderWeatherFx = GetPrivateProfileIntA("VR",
		"RenderWeatherFx", 1, ".\\vr_settings.ini") != 0;
	WorldSession::vrHandStyle = GetPrivateProfileIntA("VR",
		"VrHandStyle", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gVrWelcomePending = GetPrivateProfileIntA("VR", "WelcomeShown", 0,
		".\\vr_settings.ini") == 0;
	gVrWelcomeFirstRun = gVrWelcomePending;
	gVrProfileStore.Load(VrProfilesIniPath(), VrLegacySettingsIniPath());
	ApplyTrafficSettings();
	const int pendingDrawDistance = GetPrivateProfileIntA(
		"VR", "PendingDrawDistanceBaseline", 0, ".\\vr_settings.ini");
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	const int maxDrawDistancePct = 350;
	const float maxDrawDistanceScale = 3.5f;
#else
	const int maxDrawDistancePct = 200;
	const float maxDrawDistanceScale = 2.0f;
#endif
	if(pendingDrawDistance >= 80 && pendingDrawDistance <= maxDrawDistancePct){
		const float lod = clamp((float)pendingDrawDistance / 100.0f, 0.8f, maxDrawDistanceScale);
		FrontEndMenuManager.m_PrefsLOD = lod;
		CRenderer::ms_lodDistScale = lod;
		FrontEndMenuManager.SaveSettings();
		SaveVrInteger("PendingDrawDistanceBaseline", 0);
	}
	gVrSettingsLoaded = true;
	ReleaseUpdateCheck::StartAsync(LIBERTYVR_VERSION_TEXT);
}

void
SaveViceCityColor(void)
{
	WritePrivateProfileStringA("VR", "ColorFilter",
		gViceCityColorEnabled ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "ViceCityColor",
		gViceCityColorEnabled ? "1" : "0", ".\\vr_settings.ini");
}

void
SaveFxaa(void)
{
	char value[8];
	snprintf(value, sizeof(value), "%d", gSpatialAaMode);
	WritePrivateProfileStringA("VR", "AntiAliasing", value,
	                         ".\\vr_settings.ini");
}

void
SaveGameplayHud(void)
{
	WritePrivateProfileStringA("VR", "GameplayHud",
		gGameplayHudEnabled ? "1" : "0", ".\\vr_settings.ini");
}

// One key per cutscene name under its own section, so the list grows with
// whatever the player actually watches instead of shipping a table.
void
LoadCutsceneCameraForScene(const char *scene)
{
	gCutsceneCamera = GetPrivateProfileIntA("VRCutsceneCamera",
		scene, 0, ".\\vr_settings.ini");
	if(gCutsceneCamera < 0)
		gCutsceneCamera = 0;
}

void
SaveCutsceneCameraForScene(const char *scene)
{
	char value[16];
	snprintf(value, sizeof(value), "%d", gCutsceneCamera);
	WritePrivateProfileStringA("VRCutsceneCamera", scene, value,
		".\\vr_settings.ini");
}

void
SaveWristPanels(void)
{
	VrSettingsStore::BatchGuard storeBatch(VrSettingsStore::Global());
	auto &store = VrSettingsStore::Global();
	auto writeKey = [&store](const char *key, int v) {
		char buf[32];
		snprintf(buf, sizeof(buf), "%d", v);
		WritePrivateProfileStringA("VR", key, buf, ".\\vr_settings.ini");
		if(store.IsInitialized())
			store.SetInt("VR", key, v);
	};
	writeKey("WristRadar", gWristPanelOn[WRIST_PANEL_MAP] ? 1 : 0);
	writeKey("WristRadarUnderside", gWristPanelUnderside[WRIST_PANEL_MAP] ? 1 : 0);
	writeKey("WristRadarHand", gWristPanelHand[WRIST_PANEL_MAP] ? 1 : 0);
	writeKey("WristStatus", gWristPanelOn[WRIST_PANEL_STATUS] ? 1 : 0);
	writeKey("WristStatusUnderside", gWristPanelUnderside[WRIST_PANEL_STATUS] ? 1 : 0);
	writeKey("WristStatusHand", gWristPanelHand[WRIST_PANEL_STATUS] ? 1 : 0);
	writeKey("WristClock", gWristPanelOn[WRIST_PANEL_CLOCK] ? 1 : 0);
	writeKey("WristClockUnderside", gWristPanelUnderside[WRIST_PANEL_CLOCK] ? 1 : 0);
	writeKey("WristClockHand", gWristPanelHand[WRIST_PANEL_CLOCK] ? 1 : 0);
	writeKey("WristAmmo", gWristPanelOn[WRIST_PANEL_AMMO] ? 1 : 0);
	writeKey("WristAmmoUnderside", gWristPanelUnderside[WRIST_PANEL_AMMO] ? 1 : 0);
	writeKey("WristAmmoHand", gWristPanelHand[WRIST_PANEL_AMMO] ? 1 : 0);
	writeKey("WristPanelGazeReveal", gWristPanelGaze ? 1 : 0);
	writeKey("WristPanelGazeRangeCm", gWristPanelGazeRangeCm);
	writeKey("WristPanelsInVehicle", gWristPanelsInVehicle ? 1 : 0);
	static const char *const names[7] = {
		"Along", "Across", "Lift", "Pitch", "Yaw", "Roll", "Size"
	};
	for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
		for(int context = 0; context < WRIST_CONTEXT_COUNT; context++){
			if(context != WRIST_CONTEXT_DEFAULT)
				writeKey(WristContextKey(panel, context),
					gWristContextOwned[panel][context] ? 1 : 0);
			for(int side = 0; side < WRIST_SIDE_COUNT; side++){
				const int slot = WRIST_SLOT(context, side);
				const int values[7] = {
					gWristAlong[panel][slot], gWristAcross[panel][slot],
					gWristLift[panel][slot], gWristPitch[panel][slot],
					gWristYaw[panel][slot], gWristRoll[panel][slot],
					gWristSize[panel][slot]
				};
				for(int item = 0; item < 7; item++){
					char key[64];
					snprintf(key, sizeof(key), "Wrist%s%s%s%s",
						kWristPanelKey[panel],
						kWristContextKey[context],
						side == WRIST_SIDE_INNER ? "Inner" : "Outer",
						names[item]);
					writeKey(key, values[item]);
				}
			}
		}
}

// IMMERSIVE puts what has to be read on the arms and drops the corner
// clutter; CLASSIC is the desktop game's interface, all of it, in front of
// the face. Classic is what a new player gets.
int
CurrentHudPreset(void)
{
	if(gWristPanelOn[WRIST_PANEL_MAP] && gWristPanelOn[WRIST_PANEL_STATUS] &&
	   gWristPanelOn[WRIST_PANEL_CLOCK] && gWristPanelsInVehicle &&
	   !gHudWeaponPanel && !gHudClock)
		return VR_HUD_PRESET_IMMERSIVE;
	if(!gWristPanelOn[WRIST_PANEL_MAP] && !gWristPanelOn[WRIST_PANEL_STATUS] &&
	   !gWristPanelOn[WRIST_PANEL_CLOCK] && !gWristPanelsInVehicle &&
	   gHudWeaponPanel && gHudClock)
		return VR_HUD_PRESET_CLASSIC;
	return VR_HUD_PRESET_CUSTOM;
}

void
ApplyHudPreset(int preset)
{
	const bool immersive = preset == VR_HUD_PRESET_IMMERSIVE;
	gWristPanelOn[WRIST_PANEL_MAP] = immersive;
	gWristPanelOn[WRIST_PANEL_STATUS] = immersive;
	gWristPanelOn[WRIST_PANEL_CLOCK] = immersive;
	gWristPanelsInVehicle = immersive;
	gWristPanelGaze = immersive;
	gHudWeaponPanel = !immersive;
	gHudClock = !immersive;
	SaveWristPanels();
	SaveVrInteger("HudWeaponPanel", gHudWeaponPanel ? 1 : 0);
	SaveVrInteger("HudClock", gHudClock ? 1 : 0);
}

void
SaveVrInteger(const char *key, int value)
{
	char text[16];
	snprintf(text, sizeof(text), "%d", value);
	WritePrivateProfileStringA("VR", key, text, ".\\vr_settings.ini");
	if(VrSettingsStore::Global().IsInitialized())
		VrSettingsStore::Global().SetInt("VR", key, value);
}


} // namespace androidgame
