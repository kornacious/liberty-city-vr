// Shared renderer settings control table and per-frame Vulkan sync.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "xr_vulkan_session.h"
#include "vulkan/rwvk.h"
#include "Game.h"
#include "Renderer.h"
#include "RwHelper.h"
#include "Shadows.h"
#include "WorldSession.h"
#include "VrWorldLod.h"
#include "CutsceneMgr.h"
#include "Camera.h"

#include "RendererSettings.h"
namespace RendererSettings {
using namespace androidgame;
const Control *Controls(size_t &count) {
static const Control controls[]={
{"ColorFilter",0,1,false,[](){LoadVrSettings();return int(gViceCityColorEnabled);},[](int value){gViceCityColorEnabled=static_cast<decltype(gViceCityColorEnabled)>(value);}},
{"GenerateMipmaps",0,1,true,[](){LoadVrSettings();return int(gGenerateMipmaps);},[](int value){gGenerateMipmaps=static_cast<decltype(gGenerateMipmaps)>(value);}},
{"Ps2AlphaTest",0,1,false,[](){LoadVrSettings();return int(gPs2AlphaTest);},[](int value){gPs2AlphaTest=static_cast<decltype(gPs2AlphaTest)>(value);}},
{"LodFadeTransitions",0,1,false,[](){LoadVrSettings();return int(gLodFadeTransitions);},[](int value){gLodFadeTransitions=static_cast<decltype(gLodFadeTransitions)>(value);}},
{"WorldLodMode",0,3,false,[](){LoadVrSettings();return int(gWorldLodMode);},[](int value){gWorldLodMode=static_cast<decltype(gWorldLodMode)>(value);}},
{"AntiAliasing",0,1,false,[](){LoadVrSettings();return int(gSpatialAaMode);},[](int value){gSpatialAaMode=static_cast<decltype(gSpatialAaMode)>(value);}},
{"FxaaIntegerStencil",0,1,false,[](){LoadVrSettings();return int(gFxaaIntegerStencil);},[](int value){gFxaaIntegerStencil=static_cast<decltype(gFxaaIntegerStencil)>(value);}},
{"OpaqueOrderExperiment",0,1,false,[](){LoadVrSettings();return int(gOpaqueOrderExperiment);},[](int value){gOpaqueOrderExperiment=static_cast<decltype(gOpaqueOrderExperiment)>(value);}},
{"WorldOcclusion",0,1,false,[](){LoadVrSettings();return int(gWorldOcclusion);},[](int value){gWorldOcclusion=static_cast<decltype(gWorldOcclusion)>(value);}},
{"WorldBackface",0,1,false,[](){LoadVrSettings();return int(gWorldBackface);},[](int value){gWorldBackface=static_cast<decltype(gWorldBackface)>(value);}},
{"StaticInstances",0,1,false,[](){LoadVrSettings();return int(gStaticInstances);},[](int value){gStaticInstances=static_cast<decltype(gStaticInstances)>(value);}},
{"StaticSubmissionCache",0,1,false,[](){LoadVrSettings();return gStaticSubmissionCache;},[](int value){gStaticSubmissionCache=value;}},
{"StaticMeshCull",0,1,false,[](){LoadVrSettings();return gStaticMeshCull;},[](int value){gStaticMeshCull=value;}},
{"StaticArrayBatch",0,1,false,[](){LoadVrSettings();return gStaticArrayBatch;},[](int value){gStaticArrayBatch=value;}},
{"CrossArrayBatch",0,1,false,[](){LoadVrSettings();return gCrossArrayBatch;},[](int value){gCrossArrayBatch=value;}},
{"OpaqueMeshBatch",0,1,false,[](){LoadVrSettings();return int(gOpaqueMeshBatch);},[](int value){gOpaqueMeshBatch=static_cast<decltype(gOpaqueMeshBatch)>(value);}},
{"MaskedAlphaPassSkip",0,1,false,[](){LoadVrSettings();return int(gMaskedAlphaPassSkip);},[](int value){gMaskedAlphaPassSkip=static_cast<decltype(gMaskedAlphaPassSkip)>(value);}},
{"ClassicFoliageCutout",0,1,false,[](){LoadVrSettings();return gClassicFoliageCutout;},[](int value){gClassicFoliageCutout=value;}},
{"FoveationLevel",0,xrvk::FOVEATION_LEVEL_COUNT-1,false,[](){LoadVrSettings();return gFoveationLevel;},[](int value){gFoveationLevel=value;xrvk::setFoveationLevel(value);}},
{"SpaceWarp",0,1,false,[](){LoadVrSettings();return gSpaceWarp;},[](int value){gSpaceWarp=value!=0;if(gSpaceWarp)rw::vulkan::setDepthSamplingRequested(1);xrvk::setSpaceWarpEnabled(gSpaceWarp!=0);}},
{"EyeTrackedFoveation",0,1,false,[](){LoadVrSettings();return gEyeTrackedFoveation;},[](int value){gEyeTrackedFoveation=value!=0;xrvk::setEyeTrackedFoveationEnabled(gEyeTrackedFoveation!=0);}},
{"CompositorSharpening",0,xrvk::COMPOSITOR_SHARPENING_COUNT-1,false,[](){LoadVrSettings();return gCompositorSharpening;},[](int value){gCompositorSharpening=clamp(value,0,xrvk::COMPOSITOR_SHARPENING_COUNT-1);xrvk::setCompositorSharpeningMode(gCompositorSharpening);}},
{"CurvedTheater",0,1,false,[](){LoadVrSettings();return gCurvedTheater;},[](int value){gCurvedTheater=value!=0;xrvk::setCurvedTheaterEnabled(gCurvedTheater!=0);}},
{"VisibilityMask",0,1,false,[](){LoadVrSettings();return gVisibilityMask;},[](int value){gVisibilityMask=value!=0;xrvk::setVisibilityMaskEnabled(gVisibilityMask!=0);}},
{"DepthLayerSubmit",0,1,true,[](){LoadVrSettings();return gDepthLayerSubmit;},[](int value){gDepthLayerSubmit=value!=0;xrvk::setDepthLayerEnabled(gDepthLayerSubmit!=0);}},
{"OpaqueWorldAlphaFastPath",0,1,false,[](){LoadVrSettings();return int(gOpaqueWorldAlphaFastPath);},[](int value){gOpaqueWorldAlphaFastPath=static_cast<decltype(gOpaqueWorldAlphaFastPath)>(value);}},
{"DynamicLights",0,2,false,[](){LoadVrSettings();return int(gDynamicLights);},[](int value){gDynamicLights=static_cast<decltype(gDynamicLights)>(value);}},
{"DynamicLightIntensity",25,200,false,[](){LoadVrSettings();return int(gDynamicLightIntensity);},[](int value){gDynamicLightIntensity=static_cast<decltype(gDynamicLightIntensity)>(value);}},
{"DynamicLightGlowIntensity",25,200,false,[](){LoadVrSettings();return int(gDynamicLightGlowIntensity);},[](int value){gDynamicLightGlowIntensity=static_cast<decltype(gDynamicLightGlowIntensity)>(value);}},
{"DynamicLightMax",2,(int)rw::vulkan::MAX_POINT_LIGHTS,false,[](){LoadVrSettings();return int(gDynamicLightMax);},[](int value){gDynamicLightMax=clamp(value,2,(int)rw::vulkan::MAX_POINT_LIGHTS)&~1;}},
{"SunShadows",0,1,false,[](){LoadVrSettings();return int(gSunShadows);},[](int value){gSunShadows=value!=0?1:0;}},
{"BuildingShadows",0,1,false,[](){LoadVrSettings();return int(gBuildingShadows);},[](int value){gBuildingShadows=value!=0?1:0;}},
{"WetRoadPuddles",0,1,false,[](){LoadVrSettings();return int(gWetRoadPuddles);},[](int value){gWetRoadPuddles=value!=0?1:0;}},
{"HdrBloom",0,1,true,[](){LoadVrSettings();return int(gHdrBloom);},[](int value){gHdrBloom=value!=0?1:0;}},
{"RcasSharpening",0,100,false,[](){LoadVrSettings();return int(gRcasSharpening);},[](int value){gRcasSharpening=clamp(value,0,100);}},
{"MaxAnisotropy",1,16,false,[](){LoadVrSettings();return int(gMaxAnisotropy);},[](int value){gMaxAnisotropy=value>=12?16:value>=6?8:value>=2?4:1;}},
{"XboxNeoEffects",0,1,false,[](){LoadVrSettings();return int(gNeoEffects);},[](int value){gNeoEffects=static_cast<decltype(gNeoEffects)>(value);}},
{"XboxNeoDroplets",0,1,false,[](){LoadVrSettings();return int(gNeoDroplets);},[](int value){gNeoDroplets=static_cast<decltype(gNeoDroplets)>(value);}},
{"CarReflections",0,1,false,[](){LoadVrSettings();return int(gCarReflections);},[](int value){gCarReflections=static_cast<decltype(gCarReflections)>(value);}},
{"CarReflectionIntensity",10,200,false,[](){LoadVrSettings();return int(gCarReflectionIntensity);},[](int value){gCarReflectionIntensity=static_cast<decltype(gCarReflectionIntensity)>(value);}},
{"CarReflectionSsr",0,150,false,[](){LoadVrSettings();return int(gCarReflectionSsr);},[](int value){gCarReflectionSsr=static_cast<decltype(gCarReflectionSsr)>(value);}},
{"CarReflectionScale",1,8,true,[](){LoadVrSettings();return int(gCarReflectionScale);},[](int value){gCarReflectionScale=static_cast<decltype(gCarReflectionScale)>(value);}},
{"CarReflectionSsrDistance",0,150,false,[](){LoadVrSettings();return int(gCarReflectionSsrDistance);},[](int value){gCarReflectionSsrDistance=static_cast<decltype(gCarReflectionSsrDistance)>(value);}},
{"ModernWater",0,1,false,[](){LoadVrSettings();return int(gModernWater);},[](int value){gModernWater=static_cast<decltype(gModernWater)>(value);}},
{"WaterWaves",0,200,false,[](){LoadVrSettings();return int(gWaterWaves);},[](int value){gWaterWaves=static_cast<decltype(gWaterWaves)>(value);}},
{"WaterSpeed",0,200,false,[](){LoadVrSettings();return int(gWaterSpeed);},[](int value){gWaterSpeed=static_cast<decltype(gWaterSpeed)>(value);}},
{"WaterDistortion",0,200,false,[](){LoadVrSettings();return int(gWaterDistortion);},[](int value){gWaterDistortion=static_cast<decltype(gWaterDistortion)>(value);}},
{"WaterReflection",0,200,false,[](){LoadVrSettings();return int(gWaterReflection);},[](int value){gWaterReflection=static_cast<decltype(gWaterReflection)>(value);}},
{"WaterSheen",0,200,false,[](){LoadVrSettings();return int(gWaterSheen);},[](int value){gWaterSheen=static_cast<decltype(gWaterSheen)>(value);}},
{"WaterGlint",0,200,false,[](){LoadVrSettings();return int(gWaterGlint);},[](int value){gWaterGlint=static_cast<decltype(gWaterGlint)>(value);}},
{"WaterSparks",0,200,false,[](){LoadVrSettings();return int(gWaterSparks);},[](int value){gWaterSparks=static_cast<decltype(gWaterSparks)>(value);}},
{"FoliageSoftness",0,3,false,[](){LoadVrSettings();return int(gFoliageSoftness);},[](int value){gFoliageSoftness=static_cast<decltype(gFoliageSoftness)>(value);}},
{"OcclusionCullingModeV2",0,3,false,[](){LoadVrSettings();return int(gOcclusionCullingMode);},[](int value){gOcclusionCullingMode=static_cast<decltype(gOcclusionCullingMode)>(value);}},
{"DistanceFog",0,1,false,[](){LoadVrSettings();return int(gDistanceFog);},[](int value){gDistanceFog=value!=0;}},
{"ShadowsEnabled",0,1,false,[](){LoadVrSettings();return CShadows::IsRenderEnabled()?1:0;},[](int value){CShadows::SetRenderEnabled(value!=0);}},
{"RenderParticles",0,1,false,[](){LoadVrSettings();return WorldSession::renderParticles?1:0;},[](int value){WorldSession::renderParticles=value!=0;}},
{"RenderClouds",0,1,false,[](){LoadVrSettings();return WorldSession::renderClouds?1:0;},[](int value){WorldSession::renderClouds=value!=0;}},
{"WorldSpaceClouds",0,1,false,[](){LoadVrSettings();return WorldSession::worldSpaceClouds?1:0;},[](int value){WorldSession::worldSpaceClouds=value!=0;}},
{"RenderCoronas",0,1,false,[](){LoadVrSettings();return WorldSession::renderCoronas?1:0;},[](int value){WorldSession::renderCoronas=value!=0;}},
{"RenderWeatherFx",0,1,false,[](){LoadVrSettings();return WorldSession::renderWeatherFx?1:0;},[](int value){WorldSession::renderWeatherFx=value!=0;}},
{"VrHandStyle",0,1,false,[](){LoadVrSettings();return WorldSession::vrHandStyle?1:0;},[](int value){WorldSession::vrHandStyle=value!=0?1:0;}},
{"StickDeadzonePercent",VrStickResponse::kMinDeadzonePercent,VrStickResponse::kMaxDeadzonePercent,false,[](){LoadVrSettings();return gStickDeadzonePercent;},[](int value){gStickDeadzonePercent=clamp(value,VrStickResponse::kMinDeadzonePercent,VrStickResponse::kMaxDeadzonePercent);}},
{"StickResponseCurvePercent",VrStickResponse::kMinCurvePercent,VrStickResponse::kMaxCurvePercent,false,[](){LoadVrSettings();return gStickResponseCurvePercent;},[](int value){gStickResponseCurvePercent=clamp(value,VrStickResponse::kMinCurvePercent,VrStickResponse::kMaxCurvePercent);}},
{"SouthpawMode",0,1,false,[](){LoadVrSettings();return gSouthpawMode;},[](int value){gSouthpawMode=value!=0?1:0;}},
{"HapticStrengthPercent",0,200,false,[](){LoadVrSettings();return gHapticStrengthPercent;},[](int value){gHapticStrengthPercent=clamp(value,0,200);}},
{"DrivingGripToggle",0,1,false,[](){LoadVrSettings();return gDrivingGripToggle;},[](int value){gDrivingGripToggle=value!=0?1:0;}},
{"ForegripToggle",0,1,false,[](){LoadVrSettings();return gForegripToggle;},[](int value){gForegripToggle=value!=0?1:0;}},
{"VehicleRemapping",0,1,false,[](){LoadVrSettings();return gVehicleRemapping;},[](int value){gVehicleRemapping=value!=0?1:0;}},
{"ComfortVignette",0,1,false,[](){LoadVrSettings();return gComfortVignette;},[](int value){gComfortVignette=value!=0?1:0;}},
{"ComfortVignetteStrength",0,100,false,[](){LoadVrSettings();return gComfortVignetteStrength;},[](int value){gComfortVignetteStrength=VrComfortVignette::ClampStrengthPercent(value);}},
{"SeatedMode",0,1,false,[](){LoadVrSettings();return gSeatedMode;},[](int value){gSeatedMode=value!=0?1:0;}},
{"SeatedHeightOffsetCm",-40,60,false,[](){LoadVrSettings();return gSeatedHeightOffsetCm;},[](int value){gSeatedHeightOffsetCm=clamp(value,-40,60);}},
{"PhysicalCrouch",0,1,false,[](){LoadVrSettings();return gPhysicalCrouch;},[](int value){gPhysicalCrouch=value!=0?1:0;}},
{"VirtualStock",0,1,false,[](){LoadVrSettings();return gVirtualStock;},[](int value){gVirtualStock=value!=0?1:0;}},
{"AimSmoothing",0,1,false,[](){LoadVrSettings();return gAimSmoothing;},[](int value){gAimSmoothing=value!=0?1:0;}},
};count=sizeof(controls)/sizeof(*controls);return controls;
}
void ApplySideEffects(){
    CRenderer::SetVrOcclusionCullingMode(gOcclusionCullingMode);
    VrWorldLod::SetMode(gWorldLodMode);
    VrWorldLod::SetFadeTransitions(gLodFadeTransitions!=0);
}
}

namespace RendererSettings {
using namespace androidgame;
Frame ApplyFrame(bool theaterFrame){
	const bool cutsceneFrame =
		CGame::playingIntro ||
		CCutsceneMgr::IsCutsceneProcessing() ||
		CCutsceneMgr::IsRunning() ||
		TheCamera.m_WideScreenOn;
	const uint32 colourMode =
		(androidgame::VrColorFilterEnabled() &&
		 (!theaterFrame || cutsceneFrame) &&
		 TheCamera.m_BlurType != MOTION_BLUR_NONE ? 1u : 0u);
	uint32 r = (uint32)TheCamera.m_BlurRed;
	uint32 g = (uint32)TheCamera.m_BlurGreen;
	uint32 b = (uint32)TheCamera.m_BlurBlue;
	uint32 a = (uint32)TheCamera.m_motionBlur;
	switch(TheCamera.m_BlurType)
	{
	case MOTION_BLUR_SECURITY_CAM:
		r = 0; g = 255; b = 0; a = 128;
		break;
	case MOTION_BLUR_INTRO:
		r = 100; g = 220; b = 230; a = 158;
		break;
	case MOTION_BLUR_INTRO2:
		r = 80; g = 255; b = 230; a = 138;
		break;
	case MOTION_BLUR_INTRO3:
		r = 255; g = 60; b = 60; a = 200;
		break;
	case MOTION_BLUR_INTRO4:
		r = 255; g = 180; b = 180; a = 128;
		break;
	}
	rw::vulkan::setPostFx(colourMode, r, g, b, a, 1.0f);
	rw::vulkan::setSpatialAaMode((RwUInt32)androidgame::VrSpatialAaMode());
	rw::vulkan::setGenerateMipmaps(androidgame::VrGenerateMipmaps());
	rw::vulkan::setOpaqueOrderEnabled(androidgame::VrOpaqueOrderExperiment());
	rw::vulkan::setWorldOcclusionEnabled(androidgame::VrWorldOcclusion());
	rw::vulkan::setFxaaIntegerStencilEnabled(androidgame::VrFxaaIntegerStencil());
	rw::vulkan::setWorldBackfaceEnabled(androidgame::VrWorldBackface());
	rw::vulkan::setStaticInstancesEnabled(androidgame::VrStaticInstances());
	rw::vulkan::setStaticSubmissionCacheEnabled(gStaticSubmissionCache);
	rw::vulkan::setStaticMeshCullEnabled(gStaticMeshCull);
	rw::vulkan::setStaticArrayBatchEnabled(gStaticArrayBatch);
	rw::vulkan::setCrossArrayBatchEnabled(gCrossArrayBatch);
	rw::vulkan::setOpaqueMeshBatchEnabled(androidgame::VrOpaqueMeshBatch());
	rw::vulkan::setMaskedAlphaPassSkipEnabled(androidgame::VrMaskedAlphaPassSkip());
	rw::vulkan::setClassicFoliageCutoutEnabled(gClassicFoliageCutout);
	rw::vulkan::setOpaqueWorldAlphaFastPathEnabled(androidgame::VrOpaqueWorldAlphaFastPath());
	rw::vulkan::setPs2AlphaTestEnabled(androidgame::VrPs2AlphaTest());
	rw::vulkan::setRenderDiagnostics(androidgame::VrRenderDiagnostics());
	rw::vulkan::setMaskedMipBias(
		(rw::uint32)androidgame::VrFoliageSoftness());
	return {colourMode,r,g,b,a};
}
}
