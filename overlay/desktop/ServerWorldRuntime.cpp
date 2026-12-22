#include "common.h"
#include "ServerWorldRuntime.h"
#include "WorldSession.h"
#include "android.h"
#include "QuestProfiler.h"
#include "RendererSettings.h"
#include "VrWorldLod.h"
#include "main.h"
#include "Game.h"
#include "platform.h"
#include "crossplatform.h"
#include "Camera.h"
#include "Draw.h"
#include "Timer.h"
#include "Clock.h"
#include "Weather.h"
#include "Timecycle.h"
#include "Streaming.h"
#include "Zones.h"
#include "ZoneCull.h"
#include "Collision.h"
#include "Renderer.h"
#include "VisibilityPlugins.h"
#include "World.h"
#include "Sprite2d.h"
#include "Font.h"
#include "Clouds.h"
#include "Particle.h"
#include "Coronas.h"
#include "Shadows.h"
#include "PointLights.h"
#include "Fluff.h"
#include "SpecialFX.h"
#include "Population.h"
#include "CarCtrl.h"
#include "Accident.h"
#include "Antennas.h"
#include "Bridge.h"
#include "EventList.h"
#include "Fire.h"
#include "Glass.h"
#include "Heli.h"
#include "Object.h"
#include "Pools.h"
#include "RoadBlocks.h"
#include "Rubbish.h"
#include "Skidmarks.h"
#include "WaterCannon.h"
#include "Weapon.h"
#include "Frontend.h"
#include "Lights.h"
#include "XrMath.h"
#include "xr_vulkan_session.h"
#include "vulkan/rwvk.h"
#include "vulkan/DebugVisualization.h"

#include <algorithm>
#include <cmath>
#include <cstring>

extern bool DoRWStuffStartOfFrame_Horizon(int16, int16, int16, int16, int16, int16, int16);
extern void RenderScene();
extern void RenderEffects();
extern void DefinedState();

namespace RenderDebug {
extern long long sessionTime;
extern xrvk::GraphicsContext sessionGraphics;
}

namespace ServerWorldRuntime {
namespace {

bool gLoaded = false;
bool gAmbientModelsPrepared = false;
bool gDormant = true;
size_t gClusterRoundRobinCursor = 0;

struct SavedCameraState {
	CMatrix matrix;
	CVector gameCamPos;
	CVector camSource;
	CVector camFront;
	CVector camUp;
	float camFov = 70.0f;
	float lodDistMult = 1.0f;
	float genDistMult = 1.0f;
	float obs[3] = { 0.0f, 0.0f, 0.0f };
};

SavedCameraState CaptureCameraState()
{
	SavedCameraState st{};
	st.matrix = TheCamera.GetMatrix();
	st.gameCamPos = TheCamera.m_vecGameCamPos;
	st.camSource = TheCamera.Cams[TheCamera.ActiveCam].Source;
	st.camFront = TheCamera.Cams[TheCamera.ActiveCam].Front;
	st.camUp = TheCamera.Cams[TheCamera.ActiveCam].Up;
	st.camFov = TheCamera.Cams[TheCamera.ActiveCam].FOV;
	st.lodDistMult = TheCamera.LODDistMultiplier;
	st.genDistMult = TheCamera.GenerationDistMultiplier;
	st.obs[0] = WorldSession::observation[0];
	st.obs[1] = WorldSession::observation[1];
	st.obs[2] = WorldSession::observation[2];
	return st;
}

void RestoreCameraState(const SavedCameraState &st)
{
	TheCamera.GetMatrix() = st.matrix;
	TheCamera.m_vecGameCamPos = st.gameCamPos;
	TheCamera.Cams[TheCamera.ActiveCam].Source = st.camSource;
	TheCamera.Cams[TheCamera.ActiveCam].Front = st.camFront;
	TheCamera.Cams[TheCamera.ActiveCam].Up = st.camUp;
	TheCamera.Cams[TheCamera.ActiveCam].FOV = st.camFov;
	TheCamera.LODDistMultiplier = st.lodDistMult;
	TheCamera.GenerationDistMultiplier = st.genDistMult;
	WorldSession::Observe(st.obs[0], st.obs[1], st.obs[2]);
	TheCamera.CalculateDerivedValues();
}

void ApplyCameraPose(const CVector &pos, const CVector &right, const CVector &forward, const CVector &up,
                     double fovDeg, int width, int height, double nearClip, double farClip)
{
	TheCamera.GetMatrix().GetRight() = -right;
	TheCamera.GetMatrix().GetForward() = forward;
	TheCamera.GetMatrix().GetUp() = up;
	TheCamera.GetMatrix().GetPosition() = pos;
	TheCamera.m_vecGameCamPos = pos;
	TheCamera.Cams[TheCamera.ActiveCam].Source = pos;
	TheCamera.Cams[TheCamera.ActiveCam].Front = forward;
	TheCamera.Cams[TheCamera.ActiveCam].Up = up;
	TheCamera.Cams[TheCamera.ActiveCam].FOV = float(fovDeg);
	const float cameraDistance = 70.0f / std::max(10.0f, float(fovDeg));
	TheCamera.LODDistMultiplier = WorldLodPolicy::DetailDistanceMultiplier(cameraDistance * CRenderer::ms_lodDistScale);
	TheCamera.GenerationDistMultiplier = WorldLodPolicy::GenerationDistanceMultiplier(cameraDistance);
	WorldSession::Observe(pos.x, pos.y, pos.z);
	CDraw::SetFOV(float(fovDeg));
	CDraw::SetAspectRatio(float(width) / float(std::max(1, height)));
	TheCamera.CalculateDerivedValues();

	if(Scene.camera != nil){
		RwFrame *frame = RwCameraGetFrame(Scene.camera);
		RwMatrix *matrix = RwFrameGetMatrix(frame);
		*RwMatrixGetPos(matrix) = pos;
		*RwMatrixGetAt(matrix) = forward;
		*RwMatrixGetUp(matrix) = up;
		*RwMatrixGetRight(matrix) = -right;
		RwMatrixUpdate(matrix);
		RwFrameUpdateObjects(frame);
		RwCameraSetNearClipPlane(Scene.camera, float(nearClip));
		RwCameraSetFarClipPlane(Scene.camera, float(farClip));
		RwCameraSetFogDistance(Scene.camera, std::min(float(farClip), CTimeCycle::GetFogStart()));
		CDraw::SetNearClipZ(float(nearClip));
		CDraw::SetFarClipZ(float(farClip));
		RwV2d window = {
			float(std::tan(fovDeg * 3.141592653589793 / 360.0)),
			float(std::tan(fovDeg * 3.141592653589793 / 360.0) * double(height) / double(std::max(1, width)))
		};
		RwCameraSetViewWindow(Scene.camera, &window);
	}

	rw::vulkan::setFirstPersonAnchor(nullptr, 0, 0, 0);
	rw::vulkan::clearFirstPersonEyePoses();
	float origin[3] = {}, identity[4] = { 0, 0, 0, 1 };
	rw::vulkan::setHeadPose(origin, 0, identity);
	XrMath::Mat4 vp[2];
	const float half = float(fovDeg * 3.141592653589793 / 360.0);
	const float vertical = std::atan(std::tan(half) * float(height) / float(std::max(1, width)));
	const XrFovf xrFov{ -half, half, vertical, -vertical };
	for(int i = 0; i < 2; ++i){
		XrPosef pose{};
		pose.orientation.w = 1.0f;
		vp[i] = XrMath::multiply(
			XrMath::projectionFromFov(xrFov, float(nearClip), float(farClip)),
			XrMath::viewFromPose(pose));
	}
	rw::vulkan::setStereoViewProjection(vp[0].m, vp[1].m);
	rw::vulkan::setSgsrHorizontalFovDegrees(float(fovDeg));
}

void ApplyRenderDebugCamera(const RenderDebug::Camera &c, const ObserverRenderConfig &rc)
{
	const double x = c.rotation[0], y = c.rotation[1], z = c.rotation[2], w = c.rotation[3];
	const CVector right(float(1 - 2 * (y * y + z * z)), float(2 * (x * y + z * w)), float(2 * (x * z - y * w)));
	const CVector forward(float(2 * (x * y - z * w)), float(1 - 2 * (x * x + z * z)), float(2 * (y * z + x * w)));
	const CVector up(float(2 * (x * z + y * w)), float(2 * (y * z - x * w)), float(1 - 2 * (x * x + y * y)));
	const CVector pos(float(c.position[0]), float(c.position[1]), float(c.position[2]));
	ApplyCameraPose(pos, right, forward, up, c.fov, rc.width, rc.height, rc.nearClip, rc.farClip);
}

void BindSimAnchor(float x, float y, float z)
{
	// Anchor TheCamera cleanly above the player cluster so GTA III streaming, roadblock
	// generation, traffic generation, and ped spawning center on real players (never the observer!).
	const CVector pos(x, y, z + 16.0f);
	const CVector right(1.0f, 0.0f, 0.0f);
	const CVector forward(0.0f, 1.0f, 0.0f);
	const CVector up(0.0f, 0.0f, 1.0f);
	TheCamera.GetMatrix().GetRight() = -right;
	TheCamera.GetMatrix().GetForward() = forward;
	TheCamera.GetMatrix().GetUp() = up;
	TheCamera.GetMatrix().GetPosition() = pos;
	TheCamera.m_vecGameCamPos = pos;
	TheCamera.Cams[TheCamera.ActiveCam].Source = pos;
	TheCamera.Cams[TheCamera.ActiveCam].Front = forward;
	TheCamera.Cams[TheCamera.ActiveCam].Up = up;
	TheCamera.Cams[TheCamera.ActiveCam].FOV = 70.0f;
	TheCamera.GenerationDistMultiplier = 1.0f;
	WorldSession::Observe(pos.x, pos.y, pos.z);
	TheCamera.CalculateDerivedValues();
}

void EnsureAmbientModelsPrepared()
{
	if(gAmbientModelsPrepared)
		return;
	CStreaming::LoadInitialVehicles();
	CStreaming::StreamZoneModels(TheCamera.GetPosition());
	CStreaming::LoadAllRequestedModels(false);
	gAmbientModelsPrepared = true;
}

} // namespace

void Initialize()
{
	RenderDebug::Check(WorldSession::IsMultiplayerServer(), "ServerWorldRuntime requires EngineMode::MultiplayerServer");
	RenderDebug::Check(CGame::InitialiseOnceAfterRW(), "Initialize dedicated multiplayer world services");
}

void Shutdown()
{
	if(gLoaded){
		FlushDynamicWorldToDormant();
		CGame::ShutDown();
		gLoaded = false;
		gAmbientModelsPrepared = false;
		gDormant = true;
	}
}

void Reset(const EnvironmentConfig &env, const RenderDebug::Camera &initialView)
{
	if(gLoaded)
		vkDeviceWaitIdle(RenderDebug::sessionGraphics.device);
	Shutdown();
	mysrand(1);
	RenderDebug::Check(CGame::Initialise("DATA\\GTA3.DAT"), "Reset dedicated multiplayer world");
	gLoaded = true;
	gDormant = true;
	gAmbientModelsPrepared = false;
	gClusterRoundRobinCursor = 0;

	FrontEndMenuManager.m_bGameNotLoaded = false;
	FrontEndMenuManager.m_bMenuActive = false;
	CGame::playingIntro = false;
	gGameState = GS_PLAYING_GAME;
	CTimer::Initialise();
	CTimer::SetTimeInMilliseconds(0);
	CTimer::SetPreviousTimeInMilliseconds(0);
	CTimer::SetFrameCounter(0);

	WorldSession::ambient = false; // Stay dormant until at least 1 player connects!
	CWeather::ForceWeatherNow(env.weather);
	ObserverRenderConfig initRc{};
	ApplyRenderDebugCamera(initialView, initRc);
	CStreaming::LoadScene(TheCamera.GetPosition());
	CStreaming::LoadAllRequestedModels(false);
}

void FlushDynamicWorldToDormant()
{
	if(!gLoaded)
		return;
	for(int i = 0; i < NUM_HELIS; ++i){
		if(CHeli::pHelis[i] != nil){
			CWorld::Remove(CHeli::pHelis[i]);
			delete CHeli::pHelis[i];
			CHeli::pHelis[i] = nil;
		}
	}
	CHeli::NumRandomHelis = 0;
	for(int i = 0; i < NUM_FIRES; ++i){
		if(gFireManager.m_aFires[i].m_bIsOngoing)
			gFireManager.m_aFires[i].Extinguish();
	}
	CObject::DeleteAllTempObjects();

	if(CPedPool *pPool = CPools::GetPedPool()){
		for(int32 i = pPool->GetSize() - 1; i >= 0; --i){
			CPed *p = pPool->GetSlot(i);
			if(p == nil || p->IsPlayer() || p->bInVehicle)
				continue;
			if(p->EnteringCar())
				p->QuitEnteringCar();
			CPopulation::RemovePed(p);
		}
	}
	if(CVehiclePool *vPool = CPools::GetVehiclePool()){
		for(int32 i = vPool->GetSize() - 1; i >= 0; --i){
			CVehicle *v = vPool->GetSlot(i);
			if(v == nil || v->IsTrain() || v->IsPlane())
				continue;
			if(v->pDriver != nil){
				if(!v->pDriver->IsPlayer())
					CPopulation::RemovePed(v->pDriver);
				v->pDriver = nil;
			}
			for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
				if(v->pPassengers[j] != nil){
					if(!v->pPassengers[j]->IsPlayer())
						CPopulation::RemovePed(v->pPassengers[j]);
					v->pPassengers[j] = nil;
					if(v->m_nNumPassengers > 0)
						--v->m_nNumPassengers;
				}
			}
			CCarCtrl::RemoveFromInterestingVehicleList(v);
			CWorld::Remove(v);
			delete v;
		}
	}
	gAccidentManager.Update();
	WorldSession::ResetServerWantedPools();
	WorldSession::ambient = false;
	gDormant = true;
}

void StepSimulation(const EnvironmentConfig &env,
                    double elapsedSec,
                    double stepSec,
                    const SimClusterAnchor *clusters,
                    size_t clusterCount)
{
	if(!gLoaded)
		return;

	const bool hasPlayers = (clusters != nullptr && clusterCount > 0u);
	gDormant = !hasPlayers;
	WorldSession::ambient = hasPlayers && (env.traffic || env.pedestrians);

	RenderDebug::sessionTime = static_cast<long long>(std::llround(elapsedSec * 1e9));
	CTimer::UpdateObservationTime(
		uint64(RenderDebug::sessionTime),
		env.paused ? 0 : uint64(std::llround(stepSec * 1e9)));

	const double hour = std::fmod(env.hour + (env.clock ? elapsedSec / 60.0 : 0.0), 24.0);
	CClock::ms_nGameClockHours = uint8(hour);
	CClock::ms_nGameClockMinutes = uint8((hour - std::floor(hour)) * 60.0);
	CClock::ms_nGameClockSeconds = uint16(std::fmod(hour * 3600.0, 60.0));
	CWeather::OldWeatherType = env.weather;
	CWeather::NewWeatherType = env.nextWeather;
	CWeather::InterpolationValue = float(env.weatherBlend);
	if(!env.paused)
		CWeather::Update();
	CTimeCycle::Update();

	CSprite2d::InitPerFrame();
	CFont::InitPerFrame();
	CPointLights::InitPerFrame();

	// Dormant when 0 players are connected: observer camera can roam Liberty City freely
	// without spawning peds, cars, cops, or running world physics.
	if(!hasPlayers){
		if(!env.paused){
			CClouds::Update();
			CCoronas::DoSunAndMoon();
			CCoronas::Update();
		}
		androidgame::QuestProfilerBeginPhase(androidgame::QUEST_PROFILER_PHASE_STREAMING);
		CStreaming::Update();
		androidgame::QuestProfilerEndPhase(androidgame::QUEST_PROFILER_PHASE_STREAMING);
		return;
	}

	// Ensure initial vehicle/ped models are streamed the moment Player 1 joins.
	BindSimAnchor(clusters[0].x, clusters[0].y, clusters[0].z);
	if(WorldSession::ambient)
		EnsureAmbientModelsPrepared();

	CTheZones::Update();
#ifdef NO_ISLAND_LOADING
	if(clusterCount > 1u && CCollision::bAlreadyLoaded){
		if(CTheZones::m_CurrLevel != LEVEL_GENERIC){
			CGame::currLevel = CTheZones::m_CurrLevel;
			CCollision::ms_collisionInMemory = CGame::currLevel;
		}
	}else
#endif
	{
		CCollision::Update();
	}

	androidgame::QuestProfilerBeginPhase(androidgame::QUEST_PROFILER_PHASE_STREAMING);
	CStreaming::Update();
	androidgame::QuestProfilerEndPhase(androidgame::QUEST_PROFILER_PHASE_STREAMING);
	androidgame::VrPushDynamicLights();

	if(env.paused)
		return;

	CClouds::Update();
	CMovingThings::Update();
	CParticle::Update();
	CSpecialFX::Update();
	CCoronas::DoSunAndMoon();
	CCoronas::Update();
	CShadows::UpdateStaticShadows();
	CShadows::UpdatePermanentShadows();

	CCullZones::Update();
	CBridge::Update();
	CGlass::Update();
	CSkidmarks::Update();
	CRubbish::Update();
	CAntennas::Update();

	// Per-Cluster Full Single-Player Density Spawning:
	// Process up to 4 clusters per tick (round-robin beyond 4), dynamically raising
	// MaxNumberOfCarsInUse / MaxNumberOfPedsInUse above the current global pool count
	// by each cluster's deficit so Portland, Staunton, and Shoreside each stay at full SP density!
	const size_t stepClusters = std::min<size_t>(clusterCount, 4u);
	const int32 baseMaxCars = CCarCtrl::MaxNumberOfCarsInUse;
	const int32 baseMaxPeds = CPopulation::MaxNumberOfPedsInUse;
	const float baseCarDens = CCarCtrl::CarDensityMultiplier;
	const float basePedDens = CPopulation::PedDensityMultiplier;

	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();

	for(size_t ci = 0; ci < stepClusters; ++ci){
		const size_t idx = (gClusterRoundRobinCursor + ci) % clusterCount;
		const SimClusterAnchor &cl = clusters[idx];
		BindSimAnchor(cl.x, cl.y, cl.z);
		CTheZones::Update();
		WorldSession::BindNearestFocusTarget(cl.x, cl.y, cl.z, false);

		if(env.pedestrians){
			const int32 usedPeds = pPool ? pPool->GetNoOfUsedSpaces() : 0;
			if(cl.allowPedSpawn && cl.pedDeficit > 0u){
				CPopulation::PedDensityMultiplier = std::clamp(std::max(basePedDens, 1.0f) * float(clusterCount), 1.0f, 8.0f);
				CPopulation::MaxNumberOfPedsInUse = std::clamp<int32>(
					usedPeds + static_cast<int32>(cl.pedDeficit) + 4, 16, 480);
			}else{
				CPopulation::MaxNumberOfPedsInUse = 0;
			}
			CPopulation::Update();
		}

		if(env.traffic){
			CCarCtrl::bCarsGeneratedAroundCamera = true;
			const int32 usedVehs = vPool ? vPool->GetNoOfUsedSpaces() : 0;
			if(cl.allowTrafficSpawn && cl.vehicleDeficit > 0u){
				CCarCtrl::CarDensityMultiplier = std::clamp(std::max(baseCarDens, 1.0f) * float(clusterCount), 1.0f, 8.0f);
				CCarCtrl::MaxNumberOfCarsInUse = std::clamp<int32>(
					usedVehs + static_cast<int32>(cl.vehicleDeficit) + 6, 16, 360);
				CCarCtrl::GenerateRandomCars();
			}
		}

		CRoadBlocks::GenerateRoadBlocks();
	}
	gClusterRoundRobinCursor = (gClusterRoundRobinCursor + stepClusters) % clusterCount;

	CCarCtrl::MaxNumberOfCarsInUse = baseMaxCars;
	CPopulation::MaxNumberOfPedsInUse = baseMaxPeds;
	CCarCtrl::CarDensityMultiplier = baseCarDens;
	CPopulation::PedDensityMultiplier = basePedDens;

	// Native GTA III world subsystems & physics (no single-camera RemoveDistantCars —
	// multi-cluster distance pruning in NetStudioApp removes entities only when far from ALL clusters).
	CEventList::Update();
	gFireManager.Update();
	gAccidentManager.Update();
	CWeapon::UpdateWeapons();
	CWaterCannons::Update();
	WorldSession::BindHighestWantedFocus();
	if(CPlayerPed *hp = WorldSession::FocusPlayerPed()){
		const CVector p = hp->GetPosition();
		BindSimAnchor(p.x, p.y, p.z);
	}
	CHeli::UpdateHelis();
	CWorld::Process();
}

void RenderObserverView(const RenderDebug::Camera &observerCam,
                        const ObserverRenderConfig &rc)
{
	if(!gLoaded)
		return;

	const SavedCameraState savedSim = CaptureCameraState();
	ApplyRenderDebugCamera(observerCam, rc);

	VrWorldLod::BeginFrame(androidgame::VrWorldLodMode());
	auto &v = rw::vulkan::DebugVisualization::Get();
	v.mesh = decltype(v.mesh)(0);
	v.shading = decltype(v.shading)(0);
	v.bounds = false;
	v.collision = false;
	v.velocity = false;
	v.range = false;
	for(int i = 0; i < 9; ++i)
		v.visible[i] = true;

	rw::vulkan::uploadFinishedMips();
	SetLightsWithTimeOfDayColour(Scene.world);
	androidgame::QuestProfilerBeginPhase(androidgame::QUEST_PROFILER_PHASE_WORLD_LIST);
	CRenderer::ConstructRenderList();
	androidgame::QuestProfilerEndPhase(androidgame::QUEST_PROFILER_PHASE_WORLD_LIST);
	CHeli::SpecialHeliPreRender();
	CRenderer::PreRender();
	RenderDebug::Check(
		DoRWStuffStartOfFrame_Horizon(
			CTimeCycle::GetSkyTopRed(), CTimeCycle::GetSkyTopGreen(), CTimeCycle::GetSkyTopBlue(),
			CTimeCycle::GetSkyBottomRed(), CTimeCycle::GetSkyBottomGreen(), CTimeCycle::GetSkyBottomBlue(), 255),
		"Begin server observer viewport");
	DefinedState();
	CRenderer::SetVrPerViewCulling(true);
	RenderScene();
	RenderEffects();
	CRenderer::SetVrPerViewCulling(false);
	RwCameraEndUpdate(Scene.camera);
	RendererSettings::ApplyFrame(false);
	rw::vulkan::setFogParams(
		androidgame::VrDistanceFogEnabled() ? CTimeCycle::GetFogStart() : 0.0f,
		androidgame::VrDistanceFogEnabled() ? float(rc.farClip) : 0.0f);

	// Restore simulation anchor immediately so observer roaming never leaks into next sim tick!
	RestoreCameraState(savedSim);
}

bool IsWorldDormant()
{
	return gDormant;
}

} // namespace ServerWorldRuntime
