#include "common.h"

#include "RuntimeLog.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <algorithm>

#include "QuestProfiler.h"
#include "SimulationReplay.h"
#include "VrWorldLod.h"
#include "QuestPerfCapture.h"
#include "QuestRenderDoc.h"
#include "xr_vulkan_session.h"
#include "vulkan/rwvk.h"
#include "CarCtrl.h"
#include "QuestTrafficVisibility.h"
#include "Entity.h"
#include "Game.h"
#include "IniFile.h"
#include "ModelInfo.h"
#include "Particle.h"
#include "Physical.h"
#include "PhysicsDirector.h"
#include "VehicleVisualDirector.h"
#include "Pools.h"
#include "Population.h"
#include "Renderer.h"
#include "Streaming.h"
#include "ModelSets.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Vehicle.h"
#include "HandlingMgr.h"
#include "Wanted.h"
#include "World.h"
#include "Weapon.h"
#include "Timer.h"
#include "CutsceneMgr.h"
#include "Script.h"
#include "OculusVR.h"
#include "platform_android.h"

namespace androidgame {
namespace {

bool gProfilerEnabled;
bool gDesktopObserver;
WorldOcclusion::Preview gOcclusionPreview;
char gRenderingDetails[4096] = "WAITING FOR A RENDERED FRAME";
bool gRecordingEnabled;
questperf::ProfilingState gProfilingState;
int gCaptureDisplayMode;
std::string gCaptureContext;
std::string gLastCaptureStem;
bool gAppFrameOpen;
bool gVkBeginOpen;
bool gStepOpen;
bool gVkEndOpen;
double gAppFrameStartedMs;
double gVkBeginStartedMs;
double gStepStartedMs;
double gStepEndedMs;
double gVkEndStartedMs;
double gLogWindowStartedMs;
int gLogWindowFrames;
float gLocalCpuAppMs;
float gWindowAppMaxMs;
float gWindowPreMaxMs;
float gWindowVkBeginMaxMs;
float gWindowStepMaxMs;
float gWindowPostMaxMs;
float gWindowVkEndMaxMs;
bool gPhaseOpen[QUEST_PROFILER_PHASE_COUNT];
double gPhaseStartedMs[QUEST_PROFILER_PHASE_COUNT];
float gFramePhaseMs[QUEST_PROFILER_PHASE_COUNT];
float gPhaseSmoothedMs[QUEST_PROFILER_PHASE_COUNT];
float gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_COUNT];
float gSimOtherSmoothedMs;
float gWindowSimOtherMaxMs;
float gRenderOtherSmoothedMs;
float gWindowRenderOtherMaxMs;
float gWorldSimSmoothedMs;
float gWorldSimMaxMs;
float gEntitySimSmoothedMs[QUEST_WORLD_ENTITY_COUNT];
float gEntitySimMaxMs[QUEST_WORLD_ENTITY_COUNT];
float gWorldAnimationSmoothedMs;
float gWorldAnimationMaxMs;
float gWorldCollisionSmoothedMs;
float gWorldCollisionMaxMs;
float gWorldEntityPhaseSmoothedMs[QUEST_WORLD_ENTITY_COUNT]
	[QUEST_WORLD_SIM_PHASE_COUNT];
float gWorldEntityPhaseMaxMs[QUEST_WORLD_ENTITY_COUNT]
	[QUEST_WORLD_SIM_PHASE_COUNT];
float gFrameWorldSimMs;
uint64 gFrameRenderEntityNs[QUEST_RENDER_ENTITY_COUNT];
uint64 gFrameRenderFadingEntityNs[QUEST_RENDER_ENTITY_COUNT];
uint32 gFrameRenderEntityCalls[QUEST_RENDER_ENTITY_COUNT];
uint32 gFrameRenderFadingEntityCalls[QUEST_RENDER_ENTITY_COUNT];
uint64 gFrameVehicleRenderPhaseNs[QUEST_VEHICLE_RENDER_PHASE_COUNT];
uint32 gFrameVehicleOccupantsSubmitted;
uint32 gFrameVisibleBuildings;
uint32 gFrameVisibleRoads;
const CEntity *gFrameVisibleBuildingSlots[4096];
float gRenderEntitySmoothedMs[QUEST_RENDER_ENTITY_COUNT];
float gRenderEntityMaxMs[QUEST_RENDER_ENTITY_COUNT];
float gRenderFadingEntitySmoothedMs[QUEST_RENDER_ENTITY_COUNT];
float gRenderFadingEntityMaxMs[QUEST_RENDER_ENTITY_COUNT];
float gVehicleRenderPhaseSmoothedMs[QUEST_VEHICLE_RENDER_PHASE_COUNT];
float gVehicleRenderPhaseMaxMs[QUEST_VEHICLE_RENDER_PHASE_COUNT];
char gLogPath[512];
FILE *gLogFile;
char gCaptureDirectory[512];
questperf::Writer gCaptureWriter;
questperf::Frame gCaptureFrame;
questperf::PlayerEvents gCaptureEvents;
questperf::VehicleSpeedPeak gVehicleSpeedPeak;
uint64 gCaptureId, gPreviousCaptureStartNs;
uint32 gPlayerWeaponUses;
static_assert(QUEST_PROFILER_PHASE_COUNT == questperf::PhaseCount,
    "Update the frame-capture phase schema with the profiler phases");
QuestProfilerSnapshot gSnapshot;
int32 gPreviousSpawnTrace[16];
int32 gPreviousSpawnAttempts;
int32 gPreviousSpawnSuccess;
int32 gPreviousTrafficJobHits;
int32 gPreviousTrafficJobMisses;
int32 gPreviousTrafficJobDispatches;
int32 gPreviousTrafficJobSkips;
int32 gPreviousTrafficCruiseEligible;
int32 gPreviousTrafficCruiseHits;
int32 gPreviousTrafficCruiseMisses;
int32 gPreviousTrafficCruiseStale;
int32 gPreviousCollisionFlatScopes;
int32 gPreviousCollisionFlatBuilds;
int32 gPreviousCollisionFlatReuses;
int32 gPreviousCollisionFlatStale;
int32 gPreviousCollisionFlatOverflows;
int32 gPreviousCollisionFlatItems;
int32 gPreviousCollisionFlatSavedNodeVisits;
QuestPhysicsDirectorSnapshot gPreviousPhysicsDirector;
QuestVehicleVisualBudgetSnapshot gPreviousVehicleVisualBudget;

int32
CounterDelta(uint64 current, uint64 previous)
{
	const uint64 delta = current >= previous ? current-previous : 0;
	return (int32)Min(delta, (uint64)0x7FFFFFFF);
}

double
NowMilliseconds(void)
{
	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec*1000.0+(double)now.tv_nsec/1000000.0;
}

uint64
NowNanoseconds(void)
{
	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64)now.tv_sec*1000000000ULL+(uint64)now.tv_nsec;
}

float
Smooth(float previous, float sample)
{
	if(sample < 0.0f || sample > 1000.0f)
		return previous;
	return previous > 0.0f ? previous*0.85f+sample*0.15f : sample;
}

void
Record(float sample, float *smoothed, float *windowMaximum)
{
	*smoothed = Smooth(*smoothed, sample);
	if(sample > *windowMaximum && sample < 1000.0f)
		*windowMaximum = sample;
}

void
ResetOpenPhases(void)
{
	for(int i = 0; i < QUEST_PROFILER_PHASE_COUNT; i++)
		gPhaseOpen[i] = false;
}

void
CloseOpenPhases(double now)
{
	for(int i = 0; i < QUEST_PROFILER_PHASE_COUNT; i++){
		if(!gPhaseOpen[i])
			continue;
		const float elapsed = (float)(now-gPhaseStartedMs[i]);
		if(elapsed >= 0.0f) gCaptureFrame.phases[i] += elapsed;
		if(elapsed >= 0.0f && elapsed < 1000.0f)
			gFramePhaseMs[i] += elapsed;
		gPhaseOpen[i] = false;
		gCaptureFrame.phaseMask |= uint64(1) << i;
	}
}

questperf::Player
CapturePlayer(void)
{
	questperf::Player result;
	result.paused = CTimer::GetIsPaused();
	result.cutscene = CCutsceneMgr::IsRunning();
	result.mission = CTheScripts::IsPlayerOnAMission();
	CPlayerPed *player = FindPlayerPed();
	if(player == nil){
		gVehicleSpeedPeak.Update(nullptr, -1);
		return result;
	}
	result.valid = 1;
	result.pedState = player->GetPedState();
	result.moveState = player->m_nMoveState;
	result.health = player->m_fHealth;
	result.armour = player->m_fArmour;
	result.dead = player->DyingOrDead() || player->m_fHealth <= 0;
	result.inVehicle = player->bInVehicle && player->m_pMyVehicle != nil;
	const CVector position = player->GetPosition();
	result.x = position.x; result.y = position.y; result.z = position.z;
	result.speed = player->GetMoveSpeed().Magnitude();
	result.wanted = player->m_pWanted ? player->m_pWanted->GetWantedLevel() : 0;
	if(result.inVehicle){
		CVehicle *vehicle = player->m_pMyVehicle;
		result.vehicleModel = vehicle->GetModelIndex();
		const CVector velocity = vehicle->GetMoveSpeed();
		result.vehicleSpeedKmh = questperf::SpeedKmh(sqrtf(velocity.x*velocity.x+velocity.y*velocity.y));
		result.vehicleSpeed3dKmh = questperf::SpeedKmh(velocity.Magnitude());
		result.vehiclePeakKmh = gVehicleSpeedPeak.Update(vehicle, result.vehicleSpeedKmh);
		if(vehicle->pHandling != nil){
			result.vehicleHandlingCruiseKmh = questperf::SpeedKmh(vehicle->pHandling->Transmission.fMaxCruiseVelocity);
			result.vehicleTransmissionMaxKmh = questperf::SpeedKmh(vehicle->pHandling->Transmission.fMaxVelocity);
		}
	}else gVehicleSpeedPeak.Update(nullptr, -1);
	CWeapon *weapon = player->GetWeapon();
	if(weapon){
		result.weapon = weapon->m_eWeaponType;
		result.weaponState = weapon->m_eWeaponState;
		result.ammo = weapon->m_nAmmoTotal;
	}
	if(result.dead) result.activity = questperf::Dead;
	else if(player->GetPedState() == PED_ARRESTED) result.activity = questperf::Arrested;
	else if(result.inVehicle) result.activity = questperf::Vehicle;
	else if(player->GetPedState() == PED_FIGHT) result.activity = questperf::Melee;
	else if(player->GetPedState() == PED_ATTACK) result.activity = questperf::Attacking;
	else if(player->GetPedState() == PED_AIM_GUN) result.activity = questperf::Aiming;
	else if(player->m_nMoveState == PEDMOVE_SPRINT) result.activity = questperf::Sprinting;
	else if(player->m_nMoveState == PEDMOVE_RUN) result.activity = questperf::Running;
	else if(player->m_nMoveState == PEDMOVE_WALK) result.activity = questperf::Walking;
	else result.activity = questperf::Still;
	return result;
}

void
StartFrameCapture(void)
{
	gLastCaptureStem.clear();
	gCaptureWriter.Stop();
	gCaptureId = gPreviousCaptureStartNs = 0;
	gPlayerWeaponUses = 0;
	gCaptureEvents = {};
	gVehicleSpeedPeak = {};
	if(gCaptureDirectory[0] == '\0') return;
	mkdir(gCaptureDirectory, 0700);
	const time_t utc = time(nil);
	tm date = {};
	gmtime_r(&utc, &date);
	char stamp[40], stem[640], value[160];
	strftime(stamp, sizeof(stamp), "%Y%m%dT%H%M%SZ", &date);
	snprintf(stem, sizeof(stem), "%s/%s-%llu", gCaptureDirectory, stamp,
		(unsigned long long)NowNanoseconds());
	timespec realtime;
	clock_gettime(CLOCK_REALTIME, &realtime);
	std::string details = "version," LIBERTYVR_VERSION_TEXT "\n";
	details += std::string("execution_target,")+
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
		"windows_pcvr\n";
#else
		"quest_android\n";
#endif
	MatchedProfile::captured["setting_MsaaSamples"]=rw::vulkan::getSceneSampleCount();
	const bool profileSaved=xrvk::writeQuestProfile((std::string(stem)+".quest-profile").c_str());
	details += "quest_workload_identity," + (profileSaved ? MatchedProfile::Identity(MatchedProfile::captured) : "unavailable") + "\n";
	details += "compatibility_profile," + std::to_string(MatchedProfile::active?1:0) + "\n";
	details += "compatibility_dirty_at_start," + std::to_string(MatchedProfile::dirty?1:0) + "\n";
	details += "timing_scope,actual_execution_hardware_not_emulated_Quest\n";
	xrvk::GraphicsContext matchedGraphics{};
	if(xrvk::getContext(&matchedGraphics)) {
		details += "enabled_bc,"+std::to_string(matchedGraphics.enabledFeatures.textureCompressionBC)+"\n";
		details += "enabled_astc,"+std::to_string(matchedGraphics.enabledFeatures.textureCompressionASTC_LDR)+"\n";
		details += "enabled_etc2,"+std::to_string(matchedGraphics.enabledFeatures.textureCompressionETC2)+"\n";
	}
#ifdef __ANDROID__
	details += ModelSets::IsAstcTextureActive() ? "texture_format,astc_6x6\n" : "texture_format,original\n";
#endif
	details += "display_mode_at_start," + std::to_string(gCaptureDisplayMode) + "\n";
	details += "postfx_native_colour_policy,uniform_gain_v1_normalized_coefficients\n";
	details += "postfx_native_sampling_policy,filtered_or_integer_stencil_toggle_v2\n";
	details += "fxaa_integer_sampling_at_start," + std::to_string(rw::vulkan::getFxaaIntegerStencilEnabled()?1:0) + "\n";
	details += "masked_alpha_bound_policy,world_unorm_material_upper_bound_margin_1_over_1024_v1\n";
	details += "world_lod_mode_at_start," + std::to_string(VrWorldLod::Mode()) + "\n";
	details += "lod_fade_transition_at_start," + std::to_string(VrWorldLod::FadeTransitions()?1:0) + "\n";
	details += "world_lod_policy,current_high_only_authored_or_aggressive_optional_fade_v3\n";
	details += "world_occlusion_policy,current_frame_inner_tiles48_clip_code_fast_paths_v9\n";
	details += "world_occlusion_instrumentation,exclusive_phases_top3_zero_depth_v1\n";
	details += "world_occlusion_at_start," + std::to_string(rw::vulkan::getWorldOcclusionEnabled()?1:0) + "\n";
	details += "world_backface_policy,closed_outward_opaque_static_exterior_v1\n";
	details += "world_backface_at_start," + std::to_string(rw::vulkan::getWorldBackfaceEnabled()?1:0) + "\n";
	details += "static_instances_policy,bounded64_instances16_radius32_stereo_separation_v1\n";
	details += "static_instances_at_start," + std::to_string(rw::vulkan::getStaticInstancesEnabled()?1:0) + "\n";
	details += "static_submission_cache_at_start," + std::to_string(rw::vulkan::getStaticSubmissionCacheEnabled()?1:0) + "\n";
	details += "static_mesh_cull_at_start," + std::to_string(rw::vulkan::getStaticMeshCullEnabled()?1:0) + "\n";
	details += "static_array_batch_at_start," + std::to_string(rw::vulkan::getStaticArrayBatchEnabled()?1:0) + "\n";
	details += "cross_array_batch_at_start," + std::to_string(rw::vulkan::getCrossArrayBatchEnabled()?1:0) + "\n";
	details += "cross_array_geometry_policy,device_local_arena_v2\n";
	details += "cross_array_submission_policy,shared_array_bindings_v2\n";
	details += "static_array_page_policy,small_texture_reserve_shared_samplers_v1\n";
	details += "static_array_residency,source_frame_sampled_every_8_v1\n";
	details += "static_array_demand_admission,cached_page_candidates_v2\n";
	details += "static_array_adjacent_admission,queued_cross_run_v1\n";
	details += "cross_array_flush_breakdown,source_frame_sampled_every_8_v1\n";
	details += "world_fragment_depth_policy,explicit_early_opaque_v1\n";
	details += "masked_alpha_uploaded_policy,complete_rgba8_mip_envelope_v1\n";
	details += "classic_foliage_cutout_at_start," +
		std::to_string(rw::vulkan::getClassicFoliageCutoutEnabled() ? 1 : 0) + "\n";
	details += "static_submission_cache_counter_scope,one_vk_static_atomic_calls_entry_per_measured_collector_flush\n";
	details += "static_reuse_policy,disabled_for_static_instance_benchmark\n";
	details += "opaque_mesh_batch_at_start," + std::to_string(rw::vulkan::getOpaqueMeshBatchEnabled() ? 1 : 0) + "\n";
	details += "masked_alpha_pass_skip_at_start," + std::to_string(rw::vulkan::getMaskedAlphaPassSkipEnabled() ? 1 : 0) + "\n";
	details += "opaque_order_policy,bounded_32_adjacent_disjoint_stereo_depth_static_opaque_v3_lit_buildings\n";
	details += "opaque_order_experiment_at_start," + std::to_string(rw::vulkan::getOpaqueOrderEnabled() ? 1 : 0) + "\n";
	details += "opaque_world_alpha_fast_path_at_start," +
		std::to_string(rw::vulkan::getOpaqueWorldAlphaFastPathEnabled() ? 1 : 0) + "\n";
	details += "replay_forward_view_at_start," +
		std::to_string(xrvk::isReplayForwardViewActive() ? 1 : 0) + "\n";
	details += "renderdoc_attached_at_start," + std::to_string(QuestRenderDocAvailable() ? 1 : 0) + "\n";
	details += "simulation_replay," + gCaptureContext + "\n";
	details += "profiler_compiled," __DATE__ " " __TIME__ "\n";
	snprintf(value, sizeof(value), "start_unix_ns,%llu\nstart_monotonic_ns,%llu\n",
		(unsigned long long)realtime.tv_sec*1000000000ULL+realtime.tv_nsec,
		(unsigned long long)NowNanoseconds());
	details += value;
	details += "active_model_set,"; details += ModelSets::GetName(ModelSets::GetActive());
	details += "\nrequested_model_set,"; details += ModelSets::GetName(ModelSets::GetRequested());
	details += "\nasset_identity,selection_and_source_not_content_hash\n";
	static const char *categories[] = {"world", "vegetation", "vehicles", "peds", "weapons"};
	for(int i = 0; i < ModelSets::MODEL_CATEGORY_COUNT; ++i){
		const ModelSets::eModelSet set = ModelSets::GetActiveForCategory((ModelSets::eModelCategory)i);
		details += "active_"; details += categories[i]; details += ",";
		details += ModelSets::GetSourceName(set); details += "\n";
	}
	// Saved values are explicitly named saved_*; menu/runtime overrides can differ.
	static const char *settings[] = {"RenderScalePercent", "MsaaSamples", "CarReflections",
		"ModernWater", "DynamicLights", "GenerateMipmaps"};
	for(const char *setting : settings){
		snprintf(value, sizeof(value), "saved_%s,%d\n", setting,
			GetPrivateProfileIntA("VR", setting, -1, ".\\vr_settings.ini"));
		details += value;
	}
	if(!gCaptureWriter.Start(stem, details))
		__android_log_print(ANDROID_LOG_ERROR, "QuestPerf", "Cannot start per-frame capture");
	else gLastCaptureStem = stem;
}

void
UpdatePhaseSnapshot(void)
{
	gSnapshot.cpuGameMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_GAME];
	gSnapshot.cpuStreamingMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_STREAMING];
	gSnapshot.cpuScriptMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_SCRIPT];
	gSnapshot.cpuPreWorldMiscMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_PRE_WORLD_MISC];
	gSnapshot.cpuWorldProcessMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_WORLD_PROCESS];
	gSnapshot.cpuPostWorldCameraFxMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_POST_WORLD_CAMERA_FX];
	gSnapshot.cpuPopulationMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_POPULATION];
	gSnapshot.cpuCarMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_CAR];
	gSnapshot.cpuAudioMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_AUDIO];
	gSnapshot.cpuWorldListMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_WORLD_LIST];
	gSnapshot.cpuPreRenderMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_PRE_RENDER];
	gSnapshot.cpuSceneSetupMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_SCENE_SETUP];
	gSnapshot.cpuWorldRenderMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_WORLD_RENDER];
	gSnapshot.cpuRenderSkyMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_SKY];
	gSnapshot.cpuRenderRoadsMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_ROADS];
	gSnapshot.cpuRenderReflectionsMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_REFLECTIONS];
	gSnapshot.cpuRenderWorldMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_WORLD];
	gSnapshot.cpuRenderWaterMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_WATER];
	gSnapshot.cpuRenderFadingMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_FADING];
	gSnapshot.cpuRenderWeatherMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_WEATHER];
	gSnapshot.cpuRenderEffectsMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_RENDER_EFFECTS];
	gSnapshot.cpuRenderOtherMs = gRenderOtherSmoothedMs;
	gSnapshot.cpuUiMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_UI];
	gSnapshot.cpuParticleUpdateMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_PARTICLE_UPDATE];
	gSnapshot.cpuParticleRenderMs =
		gPhaseSmoothedMs[QUEST_PROFILER_PHASE_PARTICLE_RENDER];
	gSnapshot.cpuSimOtherMs = gSimOtherSmoothedMs;
	gSnapshot.cpuWorldSimMs = gWorldSimSmoothedMs;
	gSnapshot.cpuPedSimMs =
		gEntitySimSmoothedMs[QUEST_WORLD_ENTITY_PED];
	gSnapshot.cpuVehicleSimMs =
		gEntitySimSmoothedMs[QUEST_WORLD_ENTITY_VEHICLE];
	gSnapshot.cpuObjectSimMs =
		gEntitySimSmoothedMs[QUEST_WORLD_ENTITY_OBJECT];
	gSnapshot.cpuWorldAnimationMs = gWorldAnimationSmoothedMs;
	gSnapshot.cpuWorldCollisionMs = gWorldCollisionSmoothedMs;
	memcpy(gSnapshot.cpuWorldEntityPhaseMs,
		gWorldEntityPhaseSmoothedMs,
		sizeof(gSnapshot.cpuWorldEntityPhaseMs));
	memcpy(gSnapshot.cpuRenderEntityMs,
		gRenderEntitySmoothedMs,
		sizeof(gSnapshot.cpuRenderEntityMs));
	memcpy(gSnapshot.cpuRenderFadingEntityMs,
		gRenderFadingEntitySmoothedMs,
		sizeof(gSnapshot.cpuRenderFadingEntityMs));
	memcpy(gSnapshot.cpuVehicleRenderPhaseMs,
		gVehicleRenderPhaseSmoothedMs,
		sizeof(gSnapshot.cpuVehicleRenderPhaseMs));
}

void
UpdatePhaseMaximumSnapshot(void)
{
	gSnapshot.cpuGameMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_GAME];
	gSnapshot.cpuStreamingMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_STREAMING];
	gSnapshot.cpuScriptMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_SCRIPT];
	gSnapshot.cpuPreWorldMiscMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_PRE_WORLD_MISC];
	gSnapshot.cpuWorldProcessMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_WORLD_PROCESS];
	gSnapshot.cpuPostWorldCameraFxMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_POST_WORLD_CAMERA_FX];
	gSnapshot.cpuPopulationMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_POPULATION];
	gSnapshot.cpuCarMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_CAR];
	gSnapshot.cpuAudioMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_AUDIO];
	gSnapshot.cpuWorldListMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_WORLD_LIST];
	gSnapshot.cpuPreRenderMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_PRE_RENDER];
	gSnapshot.cpuSceneSetupMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_SCENE_SETUP];
	gSnapshot.cpuWorldRenderMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_WORLD_RENDER];
	gSnapshot.cpuRenderSkyMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_SKY];
	gSnapshot.cpuRenderRoadsMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_ROADS];
	gSnapshot.cpuRenderReflectionsMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_REFLECTIONS];
	gSnapshot.cpuRenderWorldMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_WORLD];
	gSnapshot.cpuRenderWaterMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_WATER];
	gSnapshot.cpuRenderFadingMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_FADING];
	gSnapshot.cpuRenderWeatherMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_WEATHER];
	gSnapshot.cpuRenderEffectsMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_RENDER_EFFECTS];
	gSnapshot.cpuRenderOtherMaxMs = gWindowRenderOtherMaxMs;
	gSnapshot.cpuUiMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_UI];
	gSnapshot.cpuParticleUpdateMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_PARTICLE_UPDATE];
	gSnapshot.cpuParticleRenderMaxMs =
		gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_PARTICLE_RENDER];
	gSnapshot.cpuSimOtherMaxMs = gWindowSimOtherMaxMs;
	gSnapshot.cpuWorldSimMaxMs = gWorldSimMaxMs;
	gSnapshot.cpuPedSimMaxMs =
		gEntitySimMaxMs[QUEST_WORLD_ENTITY_PED];
	gSnapshot.cpuVehicleSimMaxMs =
		gEntitySimMaxMs[QUEST_WORLD_ENTITY_VEHICLE];
	gSnapshot.cpuObjectSimMaxMs =
		gEntitySimMaxMs[QUEST_WORLD_ENTITY_OBJECT];
	gSnapshot.cpuWorldAnimationMaxMs = gWorldAnimationMaxMs;
	gSnapshot.cpuWorldCollisionMaxMs = gWorldCollisionMaxMs;
	memcpy(gSnapshot.cpuWorldEntityPhaseMaxMs,
		gWorldEntityPhaseMaxMs,
		sizeof(gSnapshot.cpuWorldEntityPhaseMaxMs));
	memcpy(gSnapshot.cpuRenderEntityMaxMs,
		gRenderEntityMaxMs,
		sizeof(gSnapshot.cpuRenderEntityMaxMs));
	memcpy(gSnapshot.cpuRenderFadingEntityMaxMs,
		gRenderFadingEntityMaxMs,
		sizeof(gSnapshot.cpuRenderFadingEntityMaxMs));
	memcpy(gSnapshot.cpuVehicleRenderPhaseMaxMs,
		gVehicleRenderPhaseMaxMs,
		sizeof(gSnapshot.cpuVehicleRenderPhaseMaxMs));
}

void
SampleDiagnostics(void)
{
	gSnapshot.streamingRequested = CStreaming::ms_numModelsRequested;
	gSnapshot.streamingPriority = CStreaming::ms_numPriorityRequests;
	gSnapshot.streamingMemoryUsed = (uint64)CStreaming::ms_memoryUsed;
	gSnapshot.streamingMemoryAvailable =
		(uint64)CStreaming::ms_memoryAvailable;
	gSnapshot.streamingVehiclesLoaded = CStreaming::ms_numVehiclesLoaded;
	gSnapshot.streamingPedsLoaded = 0;
	gSnapshot.pedTrafficPercent =
		QuestTrafficVisibility::PedPercentFromMultiplier(CIniFile::PedNumberMultiplier);
	gSnapshot.carTrafficPercent =
		QuestTrafficVisibility::CarPercentFromMultiplier(CIniFile::CarNumberMultiplier);
	gSnapshot.ambientPeds = (int32)CPopulation::ms_nTotalPeds;
	gSnapshot.targetAmbientPeds = CPopulation::VrTargetAmbientPeds;
	gSnapshot.ambientPedCap = CPopulation::MaxNumberOfPedsInUse;

	CPedPool *pedPool = CPools::GetPedPool();
	CVehiclePool *vehiclePool = CPools::GetVehiclePool();
	CObjectPool *objectPool = CPools::GetObjectPool();
	CEntryInfoNodePool *entryInfoPool = CPools::GetEntryInfoNodePool();
	gSnapshot.pedPoolUsed = pedPool != nil ?
		pedPool->GetNoOfUsedSpaces() : 0;
	gSnapshot.pedPoolSize = pedPool != nil ? pedPool->GetSize() : 0;
	gSnapshot.vehiclePoolUsed = vehiclePool != nil ?
		vehiclePool->GetNoOfUsedSpaces() : 0;
	gSnapshot.vehiclePoolSize = vehiclePool != nil ?
		vehiclePool->GetSize() : 0;
	gSnapshot.objectPoolUsed = objectPool != nil ?
		objectPool->GetNoOfUsedSpaces() : 0;
	gSnapshot.objectPoolSize = objectPool != nil ? objectPool->GetSize() : 0;
	gSnapshot.entryInfoPoolUsed = entryInfoPool != nil ?
		entryInfoPool->GetNoOfUsedSpaces() : 0;
	gSnapshot.entryInfoPoolSize = entryInfoPool != nil ?
		entryInfoPool->GetSize() : 0;
	gSnapshot.particleActive = CParticle::GetTotalActiveCount();
	gSnapshot.heliDustActive = CParticle::GetActiveCount(PARTICLE_HELI_DUST);
	gSnapshot.visibleEntities = CRenderer::GetVisibleEntityCount();
	gSnapshot.invisibleEntities = CRenderer::GetInvisibleEntityCount();
	xrvk::RenderScaleStatus renderScale = {};
	if(xrvk::getRenderScaleStatus(&renderScale)){
		gSnapshot.renderScaleRequestedPercent =
			renderScale.requestedPercent;
		gSnapshot.renderScaleSelectedPresetPercent =
			renderScale.selectedPresetPercent;
		gSnapshot.renderScaleEffectivePercent =
			renderScale.effectivePercent;
		gSnapshot.renderScaleRecommendedWidth =
			(int32)renderScale.recommendedWidth;
		gSnapshot.renderScaleRecommendedHeight =
			(int32)renderScale.recommendedHeight;
		gSnapshot.renderScaleActualWidth =
			(int32)renderScale.actualWidth;
		gSnapshot.renderScaleActualHeight =
			(int32)renderScale.actualHeight;
		gSnapshot.renderScaleRuntimeMaxWidth =
			(int32)renderScale.runtimeMaxWidth;
		gSnapshot.renderScaleRuntimeMaxHeight =
			(int32)renderScale.runtimeMaxHeight;
		gSnapshot.renderScaleFallbackReason =
			renderScale.fallbackReason;
		gSnapshot.renderScalePreviousFallbackRequest =
			renderScale.previousFallbackRequestedPercent;
		gSnapshot.renderScalePreviousFallbackPercent =
			renderScale.previousFallbackPercent;
		gSnapshot.renderScalePreviousFallbackReason =
			renderScale.previousFallbackReason;
	}
	{
		uint32 mode = 0, sceneWidth = 0, sceneHeight = 0;
		uint32 outputWidth = 0, outputHeight = 0;
		if(rw::vulkan::getSgsrStatus(&mode, &sceneWidth, &sceneHeight,
		                                 &outputWidth, &outputHeight)){
			gSnapshot.sgsrMode = (int32)mode;
			gSnapshot.sgsrSceneWidth = (int32)sceneWidth;
			gSnapshot.sgsrSceneHeight = (int32)sceneHeight;
			gSnapshot.sgsrOutputWidth = (int32)outputWidth;
			gSnapshot.sgsrOutputHeight = (int32)outputHeight;
		}
	}

	gSnapshot.spawnTopDenyReason = -1;
	gSnapshot.spawnTopDenyCount = 0;
#if defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS)
#if defined(VC_TRAFFIC_DIRECTOR)
	gSnapshot.trafficDesired = CCarCtrl::VrLocalDesired;
	gSnapshot.trafficServed = CCarCtrl::VrLocalServed;
	gSnapshot.trafficAmbient = CCarCtrl::NumVrEffectiveAmbient;
	gSnapshot.trafficPursuit = CCarCtrl::NumVrEffectivePursuit;
	gSnapshot.trafficProxies = CCarCtrl::NumVrActiveProxies;
	gSnapshot.trafficPending = CCarCtrl::NumVrPendingMaterializations;
	gSnapshot.trafficDebris = CCarCtrl::NumVrDebris;
	gSnapshot.trafficStalled = CCarCtrl::NumVrStalled;
	gSnapshot.trafficScavenged = CCarCtrl::NumVrScavengedCars;
	gSnapshot.trafficPoolReserveBlocks = CCarCtrl::NumVrPoolReserveBlocks;
	gSnapshot.trafficDirectorMs = CCarCtrl::VrDirectorLastUpdateMs;
	gSnapshot.trafficDirectorMaxMs = CCarCtrl::VrDirectorMaxUpdateMs;
#if (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) && defined(GTA_VR_WEAPONS)
	const int32 trafficJobHits = CCarCtrl::NumVrTrafficJobHits;
	const int32 trafficJobMisses = CCarCtrl::NumVrTrafficJobMisses;
	const int32 trafficJobDispatches = CCarCtrl::NumVrTrafficJobDispatches;
	const int32 trafficJobSkips = CCarCtrl::NumVrTrafficJobSkips;
	gSnapshot.trafficJobHitsPerSecond =
		trafficJobHits >= gPreviousTrafficJobHits ?
		trafficJobHits-gPreviousTrafficJobHits : 0;
	gSnapshot.trafficJobMissesPerSecond =
		trafficJobMisses >= gPreviousTrafficJobMisses ?
		trafficJobMisses-gPreviousTrafficJobMisses : 0;
	gPreviousTrafficJobHits = trafficJobHits;
	gPreviousTrafficJobMisses = trafficJobMisses;
	gSnapshot.trafficJobDispatchesPerSecond =
		trafficJobDispatches >= gPreviousTrafficJobDispatches ?
		trafficJobDispatches-gPreviousTrafficJobDispatches : 0;
	gSnapshot.trafficJobSkipsPerSecond =
		trafficJobSkips >= gPreviousTrafficJobSkips ?
		trafficJobSkips-gPreviousTrafficJobSkips : 0;
	gPreviousTrafficJobDispatches = trafficJobDispatches;
	gPreviousTrafficJobSkips = trafficJobSkips;
	gSnapshot.trafficJobMs = CCarCtrl::VrTrafficJobLastMs;
	gSnapshot.trafficJobMaxMs = CCarCtrl::VrTrafficJobMaxMs;
	gSnapshot.trafficJobBuildMs = CCarCtrl::VrTrafficJobBuildMs;
	gSnapshot.trafficJobBuildMaxMs = CCarCtrl::VrTrafficJobBuildMaxMs;
	const int32 trafficCruiseEligible = CCarCtrl::NumVrTrafficCruiseEligible;
	const int32 trafficCruiseHits = CCarCtrl::NumVrTrafficCruiseHits;
	const int32 trafficCruiseMisses = CCarCtrl::NumVrTrafficCruiseMisses;
	const int32 trafficCruiseStale = CCarCtrl::NumVrTrafficCruiseStale;
	gSnapshot.trafficCruiseEligiblePerSecond =
		trafficCruiseEligible >= gPreviousTrafficCruiseEligible ?
		trafficCruiseEligible-gPreviousTrafficCruiseEligible : 0;
	gSnapshot.trafficCruiseHitsPerSecond =
		trafficCruiseHits >= gPreviousTrafficCruiseHits ?
		trafficCruiseHits-gPreviousTrafficCruiseHits : 0;
	gSnapshot.trafficCruiseMissesPerSecond =
		trafficCruiseMisses >= gPreviousTrafficCruiseMisses ?
		trafficCruiseMisses-gPreviousTrafficCruiseMisses : 0;
	gSnapshot.trafficCruiseStalePerSecond =
		trafficCruiseStale >= gPreviousTrafficCruiseStale ?
		trafficCruiseStale-gPreviousTrafficCruiseStale : 0;
	gPreviousTrafficCruiseEligible = trafficCruiseEligible;
	gPreviousTrafficCruiseHits = trafficCruiseHits;
	gPreviousTrafficCruiseMisses = trafficCruiseMisses;
	gPreviousTrafficCruiseStale = trafficCruiseStale;
	const int32 collisionFlatScopes = CPhysical::NumVrCollisionFlatScopes;
	const int32 collisionFlatBuilds = CPhysical::NumVrCollisionFlatBuilds;
	const int32 collisionFlatReuses = CPhysical::NumVrCollisionFlatReuses;
	const int32 collisionFlatStale = CPhysical::NumVrCollisionFlatStale;
	const int32 collisionFlatOverflows = CPhysical::NumVrCollisionFlatOverflows;
	const int32 collisionFlatItems = CPhysical::NumVrCollisionFlatItems;
	const int32 collisionFlatSavedNodeVisits =
		CPhysical::NumVrCollisionFlatSavedNodeVisits;
	gSnapshot.collisionFlatScopesPerSecond =
		collisionFlatScopes >= gPreviousCollisionFlatScopes ?
		collisionFlatScopes-gPreviousCollisionFlatScopes : 0;
	gSnapshot.collisionFlatBuildsPerSecond =
		collisionFlatBuilds >= gPreviousCollisionFlatBuilds ?
		collisionFlatBuilds-gPreviousCollisionFlatBuilds : 0;
	gSnapshot.collisionFlatReusesPerSecond =
		collisionFlatReuses >= gPreviousCollisionFlatReuses ?
		collisionFlatReuses-gPreviousCollisionFlatReuses : 0;
	gSnapshot.collisionFlatStalePerSecond =
		collisionFlatStale >= gPreviousCollisionFlatStale ?
		collisionFlatStale-gPreviousCollisionFlatStale : 0;
	gSnapshot.collisionFlatOverflowsPerSecond =
		collisionFlatOverflows >= gPreviousCollisionFlatOverflows ?
		collisionFlatOverflows-gPreviousCollisionFlatOverflows : 0;
	gSnapshot.collisionFlatItemsPerSecond =
		collisionFlatItems >= gPreviousCollisionFlatItems ?
		collisionFlatItems-gPreviousCollisionFlatItems : 0;
	gSnapshot.collisionFlatSavedNodeVisitsPerSecond =
		collisionFlatSavedNodeVisits >= gPreviousCollisionFlatSavedNodeVisits ?
		collisionFlatSavedNodeVisits-gPreviousCollisionFlatSavedNodeVisits : 0;
	gPreviousCollisionFlatScopes = collisionFlatScopes;
	gPreviousCollisionFlatBuilds = collisionFlatBuilds;
	gPreviousCollisionFlatReuses = collisionFlatReuses;
	gPreviousCollisionFlatStale = collisionFlatStale;
	gPreviousCollisionFlatOverflows = collisionFlatOverflows;
	gPreviousCollisionFlatItems = collisionFlatItems;
	gPreviousCollisionFlatSavedNodeVisits = collisionFlatSavedNodeVisits;
#endif

	const QuestPhysicsDirectorSnapshot physics =
		QuestPhysicsDirectorGetSnapshot();
	gSnapshot.physicsDirectorMode = physics.mode;
	gSnapshot.physicsDirectorPreset = physics.preset;
	gSnapshot.physicsAdaptiveLevel = physics.adaptiveLevel;
	gSnapshot.physicsBudgetMs = physics.budgetMs;
	gSnapshot.physicsManagedFrameMs = physics.managedFrameMs;
	gSnapshot.physicsManagedAverageMs = physics.managedAverageMs;
	gSnapshot.physicsFull =
		physics.tierCount[QUEST_VEHICLE_PHYSICS_FULL];
	gSnapshot.physicsReduced =
		physics.tierCount[QUEST_VEHICLE_PHYSICS_REDUCED];
	gSnapshot.physicsRail =
		physics.tierCount[QUEST_VEHICLE_PHYSICS_RAIL];
	gSnapshot.physicsProxy =
		physics.tierCount[QUEST_VEHICLE_PHYSICS_PROXY];
	gSnapshot.physicsTracked = physics.trackedVehicles;
	gSnapshot.physicsOverflow = physics.overflowVehicles;
	gSnapshot.physicsClassifyMs = physics.classifyMs;
	gSnapshot.physicsCheckCollisionPerSecond = CounterDelta(
		physics.checkCollisionCalls,
		gPreviousPhysicsDirector.checkCollisionCalls);
	gSnapshot.physicsCheckSimplePerSecond = CounterDelta(
		physics.checkCollisionSimpleCalls,
		gPreviousPhysicsDirector.checkCollisionSimpleCalls);
	gSnapshot.physicsSimpleSkippedPerSecond = CounterDelta(
		physics.simpleChecksSkipped,
		gPreviousPhysicsDirector.simpleChecksSkipped);
	gSnapshot.physicsRailCollisionRunsPerSecond = CounterDelta(
		physics.railCollisionRuns,
		gPreviousPhysicsDirector.railCollisionRuns);
	gSnapshot.physicsRailCollisionSkipsPerSecond = CounterDelta(
		physics.railCollisionSkips,
		gPreviousPhysicsDirector.railCollisionSkips);
	gSnapshot.physicsProxyCollisionRunsPerSecond = CounterDelta(
		physics.proxyCollisionRuns,
		gPreviousPhysicsDirector.proxyCollisionRuns);
	gSnapshot.physicsProxyCollisionSkipsPerSecond = CounterDelta(
		physics.proxyCollisionSkips,
		gPreviousPhysicsDirector.proxyCollisionSkips);
	gSnapshot.physicsRailAiRunsPerSecond = CounterDelta(
		physics.railAiRuns, gPreviousPhysicsDirector.railAiRuns);
	gSnapshot.physicsRailAiSkipsPerSecond = CounterDelta(
		physics.railAiSkips, gPreviousPhysicsDirector.railAiSkips);
	gSnapshot.physicsProxyAiRunsPerSecond = CounterDelta(
		physics.proxyAiRuns, gPreviousPhysicsDirector.proxyAiRuns);
	gSnapshot.physicsProxyAiSkipsPerSecond = CounterDelta(
		physics.proxyAiSkips, gPreviousPhysicsDirector.proxyAiSkips);
	gSnapshot.physicsSafetyPromotionsPerSecond = CounterDelta(
		physics.safetyPromotions,
		gPreviousPhysicsDirector.safetyPromotions);
	gSnapshot.physicsImminentPromotionsPerSecond = CounterDelta(
		physics.imminentPromotions,
		gPreviousPhysicsDirector.imminentPromotions);
	gSnapshot.physicsContactPromotionsPerSecond = CounterDelta(
		physics.contactPromotions,
		gPreviousPhysicsDirector.contactPromotions);
	gSnapshot.physicsAdaptiveEscalationsPerSecond = CounterDelta(
		physics.adaptiveEscalations,
		gPreviousPhysicsDirector.adaptiveEscalations);
	gSnapshot.physicsAdaptiveRelaxationsPerSecond = CounterDelta(
		physics.adaptiveRelaxations,
		gPreviousPhysicsDirector.adaptiveRelaxations);
	const uint64 managedSimpleNs = physics.managedSimpleCollisionNs >=
		gPreviousPhysicsDirector.managedSimpleCollisionNs ?
		physics.managedSimpleCollisionNs-
			gPreviousPhysicsDirector.managedSimpleCollisionNs : 0;
	const uint64 managedAiNs = physics.managedAiNs >=
		gPreviousPhysicsDirector.managedAiNs ?
		physics.managedAiNs-gPreviousPhysicsDirector.managedAiNs : 0;
	gSnapshot.physicsManagedSimpleCollisionMs =
		(float)managedSimpleNs/1000000.0f;
	gSnapshot.physicsManagedAiMs = (float)managedAiNs/1000000.0f;
	gSnapshot.physicsRemoveAndAddSkippedPerSecond = CounterDelta(
		physics.removeAndAddSkipped,
		gPreviousPhysicsDirector.removeAndAddSkipped);
	gSnapshot.physicsSectorNodesPerSecond = CounterDelta(
		physics.sectorNodesVisited,
		gPreviousPhysicsDirector.sectorNodesVisited);
	gSnapshot.physicsBroadphaseCandidatesPerSecond = CounterDelta(
		physics.broadphaseCandidates,
		gPreviousPhysicsDirector.broadphaseCandidates);
	gSnapshot.physicsPairsAfterFilteringPerSecond = CounterDelta(
		physics.pairsAfterFiltering,
		gPreviousPhysicsDirector.pairsAfterFiltering);
	gSnapshot.physicsProcessColModelsPerSecond = CounterDelta(
		physics.processColModelsCalls,
		gPreviousPhysicsDirector.processColModelsCalls);
	gSnapshot.physicsWheelLineTestsPerSecond = CounterDelta(
		physics.wheelLineTests,
		gPreviousPhysicsDirector.wheelLineTests);
	gSnapshot.physicsTriangleTestsPerSecond = CounterDelta(
		physics.triangleTests,
		gPreviousPhysicsDirector.triangleTests);
	gSnapshot.physicsSubstepsPerSecond = CounterDelta(
		physics.substeps, gPreviousPhysicsDirector.substeps);
	gSnapshot.physicsExtraSubstepsPerSecond = CounterDelta(
		physics.extraSubsteps,
		gPreviousPhysicsDirector.extraSubsteps);
	gSnapshot.physicsRetryPassesPerSecond = CounterDelta(
		physics.retryPasses, gPreviousPhysicsDirector.retryPasses);
	gSnapshot.physicsContactManifoldsPerSecond = CounterDelta(
		physics.contactManifolds,
		gPreviousPhysicsDirector.contactManifolds);
	gSnapshot.physicsRemoveAndAddPerSecond = CounterDelta(
		physics.removeAndAddCalls,
		gPreviousPhysicsDirector.removeAndAddCalls);
	const uint64 removeAndAddNs = physics.removeAndAddNs >=
		gPreviousPhysicsDirector.removeAndAddNs ?
		physics.removeAndAddNs-gPreviousPhysicsDirector.removeAndAddNs : 0;
	gSnapshot.physicsRemoveAndAddMs =
		(float)removeAndAddNs/1000000.0f;
	gPreviousPhysicsDirector = physics;

	const QuestVehicleVisualBudgetSnapshot visual =
		QuestVehicleVisualBudgetGetSnapshot();
	gSnapshot.vehicleVisualBudgetMode = visual.mode;
	gSnapshot.vehicleVisualHighPerSecond = CounterDelta(
		visual.highVehicleSubmissions,
		gPreviousVehicleVisualBudget.highVehicleSubmissions);
	gSnapshot.vehicleVisualVloPerSecond = CounterDelta(
		visual.vloVehicleSubmissions,
		gPreviousVehicleVisualBudget.vloVehicleSubmissions);
	gSnapshot.vehicleVisualAtomicsSkippedPerSecond = CounterDelta(
		visual.atomicsSkipped,
		gPreviousVehicleVisualBudget.atomicsSkipped);
	gSnapshot.vehicleVisualOccupantsSkippedPerSecond = CounterDelta(
		visual.occupantsSkipped,
		gPreviousVehicleVisualBudget.occupantsSkipped);
	gPreviousVehicleVisualBudget = visual;
#endif

#if defined(VC_TRAFFIC_DIRECTOR)
	const int32 attempts = CCarCtrl::NumVrSpawnAttempts;
	const int32 successes = CCarCtrl::NumVrSpawnSuccess;
	gSnapshot.spawnAttemptsPerSecond =
		attempts >= gPreviousSpawnAttempts ?
		attempts-gPreviousSpawnAttempts : 0;
	gSnapshot.spawnSuccessPerSecond =
		successes >= gPreviousSpawnSuccess ?
		successes-gPreviousSpawnSuccess : 0;
	gSnapshot.spawnDeniedPerSecond = Max(0,
		gSnapshot.spawnAttemptsPerSecond-
		gSnapshot.spawnSuccessPerSecond);
	gPreviousSpawnAttempts = attempts;
	gPreviousSpawnSuccess = successes;
	for(int i = 0; i < 16; i++){
		const int32 current = CCarCtrl::VrSpawnTrace[i];
		const int32 delta = current >= gPreviousSpawnTrace[i] ?
			current-gPreviousSpawnTrace[i] : 0;
		gSnapshot.spawnReasonPerSecond[i] = delta;
		gPreviousSpawnTrace[i] = current;
		if(i != 12 && delta > gSnapshot.spawnTopDenyCount){
			gSnapshot.spawnTopDenyCount = delta;
			gSnapshot.spawnTopDenyReason = i;
		}
	}
#endif
#endif
}

} // namespace

void
QuestProfilerSetLogDirectory(const char *directory)
{
	gLogPath[0] = '\0';
	gCaptureDirectory[0] = '\0';
	if(directory == nil || directory[0] == '\0')
		return;
	snprintf(gLogPath, sizeof(gLogPath), "%s/quest_perf.csv", directory);
	snprintf(gCaptureDirectory, sizeof(gCaptureDirectory), "%s/perf-captures", directory);
}

static void UpdateProfilerRecording(bool enabled);

void
QuestProfilerSetDisplayMode(int mode)
{
	gCaptureDisplayMode = mode >= 0 && mode <= 3 ? mode : 0;
	gProfilingState.display = gCaptureDisplayMode;
	gProfilerEnabled = gProfilingState.Collecting() || gDesktopObserver;
	rw::vulkan::setGpuFrameTimingEnabled(gProfilerEnabled ? 1 : 0);
	xrvk::setPerformanceMetricsEnabled(gProfilerEnabled);
}

void QuestProfilerSetEnabled(bool enabled)
{
	gProfilingState.active = enabled;
	UpdateProfilerRecording(gProfilingState.Recording());
}

bool QuestProfilerIsRecording() { return gRecordingEnabled; }
void QuestProfilerSetReplayProfiling(int state)
{
	gProfilingState.replay = state;
	UpdateProfilerRecording(gProfilingState.Recording());
}

int QuestProfilerGetDisplayMode(){ return gCaptureDisplayMode; }
void QuestProfilerSetDesktopObserver(bool enabled)
{
	if(gDesktopObserver == enabled) return;
	gDesktopObserver = enabled;
	QuestProfilerSetDisplayMode(gCaptureDisplayMode);
}

const char *QuestProfilerRenderingDetails() { return gRenderingDetails; }
const unsigned char *QuestProfilerOcclusionMap(int eye,int *size) {
    *size=WorldOcclusion::Size;
    return gOcclusionPreview.valid && eye>=0 && eye<2 ? gOcclusionPreview.eye[eye].data() : nullptr;
}

static void UpdateRenderingDetails()
{
    gOcclusionPreview=rw::vulkan::getWorldOcclusionPreview();
	std::string lines;
	char row[160];
	const auto &p = gSnapshot;
	snprintf(row,sizeof(row),"FPS %.1f CPU STEP %.2f BUDGET %.2f MS\n",p.appFps,p.cpuStepMs,p.frameBudgetMs); lines += row;
	if(p.gpuVulkanValid){
		snprintf(row,sizeof(row),"VULKAN GPU %.2f MS\n",p.gpuVulkanMs); lines += row;
	}else lines += "VULKAN GPU N/A\n";
	snprintf(row,sizeof(row),"CPU LIST %.2f PRE %.2f RENDER %.2f MS\n",p.cpuWorldListMs,p.cpuPreRenderMs,p.cpuWorldRenderMs); lines += row;
	snprintf(row,sizeof(row),"VIEW MODE %d BACKFACE %s\n",CRenderer::GetVrOcclusionCullingMode(),rw::vulkan::getWorldBackfaceEnabled()?"ON":"OFF"); lines += row;
	const auto o = rw::vulkan::getWorldOcclusionStats();
	snprintf(row,sizeof(row),"GEOMETRY OCCLUSION %s (%s)\n",
		rw::vulkan::getWorldOcclusionEnabled()?"ON":"OFF",
		rw::vulkan::isGpuWorldOcclusionActive()?"GPU HI-Z":"IDLE"); lines += row;
	snprintf(row,sizeof(row),"TESTED %u CULLED %u VISIBLE %u\n",o.candidates,o.rejected,o.visible); lines += row;
	snprintf(row,sizeof(row),"FAIL OPEN INVALID %u BUDGET %u\n",o.invalid,o.budget); lines += row;
	snprintf(row,sizeof(row),"OCCLUDERS %u CELLS L/R %u/%u\n",o.occluders,o.leftCells,o.rightCells); lines += row;
	snprintf(row,sizeof(row),"OCC BUILD %.3f QUERY %.3f MS\n",o.buildMs,o.queryMs); lines += row;
    if(o.buildPhasesValid){
        snprintf(row,sizeof(row),"GATHER %.3f BOUNDS %.3f MS\n",o.buildPhaseMs[WorldOcclusion::BuildGather],o.buildPhaseMs[WorldOcclusion::BuildBounds]);lines+=row;
        snprintf(row,sizeof(row),"MATERIAL %.3f CACHE %.3f MS\n",o.buildPhaseMs[WorldOcclusion::BuildMaterials],o.buildPhaseMs[WorldOcclusion::BuildCache]);lines+=row;
        snprintf(row,sizeof(row),"CLIP/SEL/RAST %.3f/%.3f/%.3f\n",o.buildPhaseMs[WorldOcclusion::BuildProjection],o.buildPhaseMs[WorldOcclusion::BuildSelect],o.buildPhaseMs[WorldOcclusion::BuildRaster]);lines+=row;
    }else lines+="OCC PHASE TIMING N/A\n";
    const auto sourceRanks=WorldOcclusion::TopNoDepthSources(o);
    for(unsigned rank=0;rank<WorldOcclusion::TopSourceCount;++rank){
        const int slot=sourceRanks[rank];if(slot<0)continue;
        const auto &source=o.contributions[unsigned(slot)];
        snprintf(row,sizeof(row),"S%d M%d ZERO %u/%u ADD %u\n",slot,source.model,source.noDepth,source.attempted,source.improved);lines+=row;
    }

    snprintf(row,sizeof(row),"COVERAGE L/R %.1f%% / %.1f%%\n",100.0*o.leftCells/(WorldOcclusion::Size*WorldOcclusion::Size),100.0*o.rightCells/(WorldOcclusion::Size*WorldOcclusion::Size)); lines += row;
    snprintf(row,sizeof(row),"SOURCES IN %u USED %u NO OPAQUE %u\n",o.occluderCandidates,o.sourceObjects,o.sourceNoOpaque); lines += row;
    snprintf(row,sizeof(row),"MESH OPAQUE %u ALPHA %u UNSUP %u\n",o.meshOpaque,o.meshAlpha,o.meshUnsupported); lines += row;
    snprintf(row,sizeof(row),"CLIPPED %u PROJECTED %u DROP %u\n",o.sourceClipped,o.sourceProjected,o.sourceProjectionRejected); lines += row;
    snprintf(row,sizeof(row),"CLIP IN/OUT/CROSS %u/%u/%u\n",o.clipProfile.inside,o.clipProfile.outside,o.clipProfile.crossing);lines+=row;
    snprintf(row,sizeof(row),"CLIP REF/BAD/PLANES %u/%u/%u\n",o.clipProfile.boundary,o.clipProfile.invalid,o.clipProfile.planeVisits);lines+=row;
    snprintf(row,sizeof(row),"WORK C/R/E %u/%u/%u\n",o.rasterTests,o.rasterRows,o.edgeTests); lines += row;
    snprintf(row,sizeof(row),"POLY IN %u KEEP %u DROP %u\n",o.polygonCandidates,o.selectedPolygons,o.selectionDropped);lines+=row;
    snprintf(row,sizeof(row),"RASTER SKIP %u NO DEPTH %u EDGE %u\n",o.rasterBudgetSkipped,o.noDepthPolygons,o.edgeTests);lines+=row;
    snprintf(row,sizeof(row),"DEPTH SKIP POLY %u EYES %u\n",o.redundantPolygons,o.redundantEyes);lines+=row;
    snprintf(row,sizeof(row),"TILE/CELL %u/%u CHECKS %u\n",o.tileSkippedCells,o.depthSkippedCells,o.redundancyTests);lines+=row;
    snprintf(row,sizeof(row),"SPAN R/C %u/%u FALL %u\n",o.spanRows,o.spanCells,o.spanFallbackRows);lines+=row;
	const auto b = rw::vulkan::getOpaqueMeshBatchStats();
	const auto i = rw::vulkan::getStaticInstancesStats();
	snprintf(row,sizeof(row),"BATCH %s:%u INST %s:%u\n",rw::vulkan::getOpaqueMeshBatchEnabled()?"ON":"OFF",b.savedDraws,rw::vulkan::getStaticInstancesEnabled()?"ON":"OFF",i.savedDraws); lines += row;
	const auto lod = VrWorldLod::GetStats();
	snprintf(row,sizeof(row),"LOD MODE %d HIGH %u LOWER %u LOD %u\n",VrWorldLod::Mode(),lod.highSelections,lod.lowerSelections,lod.lodSelections); lines += row;
	GpuPassProfile::Result sample;
	const bool complete=rw::vulkan::getGpuPassProfile(&sample) && sample.status==GpuPassProfile::Complete;
	GpuPassProfile::FormatTimingRows(sample,row,sizeof(row));lines+=row;
	if(complete && sample.geometry){
		unsigned long long draws=0,triangles=0,alpha=0;
		for(const auto &pass:sample.geometry->passes){
			draws+=pass[DrawProfile::Draws]; triangles+=pass[DrawProfile::Triangles]; alpha+=pass[DrawProfile::Alpha];
		}
		snprintf(row,sizeof(row),"GPU SAMPLE %llu TOTAL %.2f MS\n",(unsigned long long)sample.frameId,sample.frameMs); lines += row;
		snprintf(row,sizeof(row),"DRAWS %llu TRI %.1fK ALPHA %llu\n",draws,double(triangles)/1000,alpha); lines += row;
        unsigned order[DrawProfile::PassCount];
        for(unsigned pass=0;pass<DrawProfile::PassCount;++pass)order[pass]=pass;
        std::sort(order,order+DrawProfile::PassCount,[&](unsigned a,unsigned b){
            return sample.geometry->passes[a][DrawProfile::Draws]>sample.geometry->passes[b][DrawProfile::Draws];
        });
        unsigned remaining=0;
        for(unsigned rank=0;rank<DrawProfile::PassCount;++rank){
            const unsigned pass=order[rank];const auto *c=sample.geometry->passes[pass];
            if(!c[DrawProfile::Draws])continue;
            if(rank>=4){remaining+=c[DrawProfile::Draws];continue;}
            snprintf(row,sizeof(row),"%s: %u DRAWS %.1fK TRI\n",GpuPassProfile::Name(pass),c[DrawProfile::Draws],double(c[DrawProfile::Triangles])/1000);lines+=row;
        }
        if(remaining){snprintf(row,sizeof(row),"OTHER PASSES: %u DRAWS\n",remaining);lines+=row;}

	}else lines += "GPU DRAW SAMPLE N/A - WAITING\n";
	lines += "GPU SAMPLED 1/8; TOP 4 DRAW BUCKETS\n";
	snprintf(gRenderingDetails,sizeof(gRenderingDetails),"%s",lines.c_str());
}
const char *QuestProfilerGetCaptureStem(){ return gLastCaptureStem.c_str(); }
void QuestProfilerSetCaptureContext(const char *context){
	gCaptureContext = context ? context : "";
	for(char &c : gCaptureContext) if(c == ',' || c == '\n' || c == '\r') c = '_';
}

static void
UpdateProfilerRecording(bool enabled)
{
	if(gRecordingEnabled == enabled)
		return;
	gRecordingEnabled = enabled;
	gProfilerEnabled = gProfilingState.Collecting() || gDesktopObserver;
	if(enabled) StartFrameCapture();
	else {
		rw::vulkan::setStaticArrayResidencySampling(false);
		rw::vulkan::setCrossArrayTimingSampling(false);
		gCaptureWriter.Stop();
	}
	if(gLogFile != nil){
		fclose(gLogFile);
		gLogFile = nil;
	}
	if(enabled && gLogPath[0] != '\0'){
		gLogFile = fopen(gLogPath, "w");
		if(gLogFile != nil){
			fputs("time_s,fps,cpu_app_ms,cpu_app_max_ms,"
			      "pre_ms,pre_max_ms,vk_begin_ms,vk_begin_max_ms,"
			      "step_ms,step_max_ms,post_ms,post_max_ms,"
			      "vk_end_ms,vk_end_max_ms,gap_ms,"
			      "gpu_app_ms,gpu_vk_ms,budget_ms,"
			      "game_ms,game_max_ms,streaming_ms,streaming_max_ms,"
			      "script_ms,script_max_ms,pre_world_misc_ms,pre_world_misc_max_ms,"
			      "world_process_ms,world_process_max_ms,"
			      "post_world_camera_fx_ms,post_world_camera_fx_max_ms,"
			      "sim_other_ms,sim_other_max_ms,audio_ms,audio_max_ms,"
			      "world_list_ms,world_list_max_ms,"
			      "pre_render_ms,pre_render_max_ms,"
			      "scene_setup_ms,scene_setup_max_ms,"
			      "world_render_ms,world_render_max_ms,"
			      "ui_ms,ui_max_ms,population_ms,population_max_ms,"
			      "car_ms,car_max_ms,stream_req,stream_prio,"
			      "stream_mem_used,stream_mem_available,"
			      "stream_vehicles,stream_peds,ped_percent,car_percent,"
			      "ped_ambient,ped_target,ped_cap,ped_pool_used,ped_pool_size,"
			      "vehicle_pool_used,vehicle_pool_size,object_pool_used,"
			      "object_pool_size,visible_entities,invisible_entities,"
			      "visible_buildings,visible_roads,active_occluders,"
			      "occlusion_culling_mode,"
			      "traffic_desired,traffic_served,traffic_ambient,"
			      "traffic_pursuit,traffic_proxies,traffic_pending,"
			      "traffic_debris,traffic_stalled,traffic_scavenged,"
			      "traffic_pool_blocks,traffic_director_ms,"
			      "traffic_director_max_ms,spawn_attempt_s,spawn_ok_s,"
			      "spawn_deny_s,spawn_top_reason,spawn_top_count,"
			      "spawn_no_model_s,spawn_coors_s,spawn_dice_s,"
			      "spawn_colliding_s,spawn_closeness_s,spawn_lanes_s,"
			      "spawn_nowhere_s,spawn_ground_s,spawn_too_far_s,"
			      "spawn_in_view_s,spawn_approach_s,spawn_cops_blocked_s,"
			      "spawn_ok_trace_s,spawn_cell_seen_s,"
			      "spawn_pool_reserve_s,spawn_demand_s,"
			      "world_sim_ms,world_sim_max_ms,ped_sim_ms,ped_sim_max_ms,"
			      "vehicle_sim_ms,vehicle_sim_max_ms,object_sim_ms,object_sim_max_ms,"
			      "world_animation_ms,world_animation_max_ms,"
			      "world_collision_ms,world_collision_max_ms,"
			      "ped_control_calls,vehicle_control_calls,collision_calls,"
			      "entry_info_pool_used,entry_info_pool_size,"
			      "particle_update_ms,particle_update_max_ms,"
			      "particle_render_ms,particle_render_max_ms,"
			      "particle_active,heli_dust_active,"
			      "ped_animation_ms,ped_animation_max_ms,"
			      "ped_control_ms,ped_control_max_ms,"
			      "ped_postponed_control_ms,ped_postponed_control_max_ms,"
			      "ped_collision_ms,ped_collision_max_ms,"
			      "ped_shift_ms,ped_shift_max_ms,"
			      "ped_transform_ms,ped_transform_max_ms,"
			      "vehicle_animation_ms,vehicle_animation_max_ms,"
			      "vehicle_control_ms,vehicle_control_max_ms,"
			      "vehicle_postponed_control_ms,vehicle_postponed_control_max_ms,"
			      "vehicle_collision_ms,vehicle_collision_max_ms,"
			      "vehicle_shift_ms,vehicle_shift_max_ms,"
			      "vehicle_transform_ms,vehicle_transform_max_ms,"
			      "traffic_job_hit_s,traffic_job_miss_s,"
			      "traffic_job_ms,traffic_job_max_ms,"
			      "render_sky_ms,render_sky_max_ms,"
			      "render_roads_ms,render_roads_max_ms,"
			      "render_reflections_ms,render_reflections_max_ms,"
			      "render_world_ms,render_world_max_ms,"
			      "render_water_ms,render_water_max_ms,"
			      "render_fading_ms,render_fading_max_ms,"
			      "render_weather_ms,render_weather_max_ms,"
			      "render_effects_ms,render_effects_max_ms,"
			      "render_other_ms,render_other_max_ms,"
			      "traffic_job_dispatch_s,traffic_job_skip_s,"
			      "traffic_job_build_ms,traffic_job_build_max_ms,"
			      "render_entity_vehicle_ms,render_entity_vehicle_max_ms,"
			      "render_entity_vehicle_calls,"
			      "render_entity_ped_ms,render_entity_ped_max_ms,"
			      "render_entity_ped_calls,"
			      "render_entity_static_ms,render_entity_static_max_ms,"
			      "render_entity_static_calls,"
			      "render_fading_vehicle_ms,render_fading_vehicle_max_ms,"
			      "render_fading_vehicle_calls,"
			      "render_fading_ped_ms,render_fading_ped_max_ms,"
			      "render_fading_ped_calls,"
			      "render_fading_static_ms,render_fading_static_max_ms,"
			      "render_fading_static_calls,"
			      "render_vehicle_lighting_ms,render_vehicle_lighting_max_ms,"
			      "render_vehicle_occupants_ms,render_vehicle_occupants_max_ms,"
			      "render_vehicle_body_ms,render_vehicle_body_max_ms,"
			      "render_vehicle_alpha_ms,render_vehicle_alpha_max_ms,"
			      "render_vehicle_occupants_submitted,"
			      "cpu_perf_requested,cpu_perf_active,"
			      "cpu_perf_supported,cpu_boost_blocked,"
			      "gpu_perf_requested,gpu_perf_active,"
			      "traffic_job_cruise_eligible_s,"
			      "traffic_job_cruise_hit_s,"
			      "traffic_job_cruise_miss_s,"
			      "traffic_job_cruise_stale_s,"
			      "collision_flat_scope_s,"
			      "collision_flat_build_s,"
			      "collision_flat_reuse_s,"
			      "collision_flat_stale_s,"
			      "collision_flat_overflow_s,"
			      "collision_flat_items_s,"
			      "collision_flat_saved_nodes_s,"
			      "physics_director_mode,physics_full,physics_reduced,"
			      "physics_rail,physics_proxy,physics_tracked,physics_overflow,"
			      "physics_classify_ms,physics_check_collision_s,"
			      "physics_check_simple_s,physics_simple_skipped_s,"
			      "physics_sector_nodes_s,physics_broadphase_candidates_s,"
			      "physics_pairs_filtered_s,physics_colmodels_s,"
			      "physics_wheel_line_tests_s,physics_triangle_tests_s,"
			      "physics_substeps_s,physics_extra_substeps_s,"
			      "physics_retry_passes_s,physics_manifolds_s,"
			      "physics_remove_add_s,physics_remove_add_ms,"
			      "physics_preset,physics_adaptive_level,physics_budget_ms,"
			      "physics_managed_frame_ms,physics_managed_avg_ms,"
			      "physics_rail_collision_run_s,physics_rail_collision_skip_s,"
			      "physics_proxy_collision_run_s,physics_proxy_collision_skip_s,"
			      "physics_rail_ai_run_s,physics_rail_ai_skip_s,"
			      "physics_proxy_ai_run_s,physics_proxy_ai_skip_s,"
			      "physics_safety_promotions_s,physics_imminent_promotions_s,"
			      "physics_contact_promotions_s,physics_adaptive_up_s,"
			      "physics_adaptive_down_s,physics_managed_simple_ms,"
			      "physics_managed_ai_ms,physics_remove_add_skipped_s,"
			      "vehicle_visual_mode,vehicle_visual_vhi_s,"
			      "vehicle_visual_vlo_s,vehicle_visual_atomics_skipped_s,"
			      "vehicle_visual_occupants_skipped_s,"
			      "render_scale_requested,render_scale_selected,"
			      "render_scale_effective,render_width,render_height,"
			      "render_recommended_width,render_recommended_height,"
			      "render_max_width,render_max_height,"
			      "render_scale_fallback,render_scale_previous_request,"
			      "render_scale_previous_percent,"
			      "render_scale_previous_fallback,sgsr_mode,"
			      "sgsr_scene_width,sgsr_scene_height,sgsr_output_width,"
			      "sgsr_output_height\n", gLogFile);
			fflush(gLogFile);
			if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
				"persistent log opened: %s", gLogPath);
		}else
			__android_log_print(ANDROID_LOG_ERROR, "QuestPerf",
				"cannot open persistent log: %s", gLogPath);
	}
	gAppFrameOpen = false;
	gVkBeginOpen = false;
	gStepOpen = false;
	gVkEndOpen = false;
	gSnapshot = {};
	gSnapshot.spawnTopDenyReason = -1;
	gLocalCpuAppMs = 0.0f;
	gWindowAppMaxMs = 0.0f;
	gWindowPreMaxMs = 0.0f;
	gWindowVkBeginMaxMs = 0.0f;
	gWindowStepMaxMs = 0.0f;
	gWindowPostMaxMs = 0.0f;
	gWindowVkEndMaxMs = 0.0f;
	memset(gPhaseStartedMs, 0, sizeof(gPhaseStartedMs));
	memset(gFramePhaseMs, 0, sizeof(gFramePhaseMs));
	memset(gPhaseSmoothedMs, 0, sizeof(gPhaseSmoothedMs));
	memset(gWindowPhaseMaxMs, 0, sizeof(gWindowPhaseMaxMs));
	gSimOtherSmoothedMs = 0.0f;
	gWindowSimOtherMaxMs = 0.0f;
	gRenderOtherSmoothedMs = 0.0f;
	gWindowRenderOtherMaxMs = 0.0f;
	gWorldSimSmoothedMs = 0.0f;
	gWorldSimMaxMs = 0.0f;
	gFrameWorldSimMs = 0.0f;
	memset(gEntitySimSmoothedMs, 0, sizeof(gEntitySimSmoothedMs));
	memset(gEntitySimMaxMs, 0, sizeof(gEntitySimMaxMs));
	gWorldAnimationSmoothedMs = 0.0f;
	gWorldAnimationMaxMs = 0.0f;
	gWorldCollisionSmoothedMs = 0.0f;
	gWorldCollisionMaxMs = 0.0f;
	memset(gWorldEntityPhaseSmoothedMs, 0,
		sizeof(gWorldEntityPhaseSmoothedMs));
	memset(gWorldEntityPhaseMaxMs, 0,
		sizeof(gWorldEntityPhaseMaxMs));
	memset(gFrameRenderEntityNs, 0, sizeof(gFrameRenderEntityNs));
	memset(gFrameRenderFadingEntityNs, 0,
		sizeof(gFrameRenderFadingEntityNs));
	memset(gFrameRenderEntityCalls, 0,
		sizeof(gFrameRenderEntityCalls));
	memset(gFrameRenderFadingEntityCalls, 0,
		sizeof(gFrameRenderFadingEntityCalls));
	memset(gFrameVehicleRenderPhaseNs, 0,
		sizeof(gFrameVehicleRenderPhaseNs));
	gFrameVehicleOccupantsSubmitted = 0;
	memset(gRenderEntitySmoothedMs, 0,
		sizeof(gRenderEntitySmoothedMs));
	memset(gRenderEntityMaxMs, 0, sizeof(gRenderEntityMaxMs));
	memset(gRenderFadingEntitySmoothedMs, 0,
		sizeof(gRenderFadingEntitySmoothedMs));
	memset(gRenderFadingEntityMaxMs, 0,
		sizeof(gRenderFadingEntityMaxMs));
	memset(gVehicleRenderPhaseSmoothedMs, 0,
		sizeof(gVehicleRenderPhaseSmoothedMs));
	memset(gVehicleRenderPhaseMaxMs, 0,
		sizeof(gVehicleRenderPhaseMaxMs));
	memset(gPreviousSpawnTrace, 0, sizeof(gPreviousSpawnTrace));
	gPreviousSpawnAttempts = 0;
	gPreviousSpawnSuccess = 0;
	gPreviousTrafficJobHits = 0;
	gPreviousTrafficJobMisses = 0;
	gPreviousTrafficJobDispatches = 0;
	gPreviousTrafficJobSkips = 0;
	gPreviousTrafficCruiseEligible = 0;
	gPreviousTrafficCruiseHits = 0;
	gPreviousTrafficCruiseMisses = 0;
	gPreviousTrafficCruiseStale = 0;
	gPreviousCollisionFlatScopes = 0;
	gPreviousCollisionFlatBuilds = 0;
	gPreviousCollisionFlatReuses = 0;
	gPreviousCollisionFlatStale = 0;
	gPreviousCollisionFlatOverflows = 0;
	gPreviousCollisionFlatItems = 0;
	gPreviousCollisionFlatSavedNodeVisits = 0;
	gPreviousPhysicsDirector = {};
	gPreviousVehicleVisualBudget = {};
#if defined(VC_TRAFFIC_DIRECTOR)
	memcpy(gPreviousSpawnTrace, CCarCtrl::VrSpawnTrace,
		sizeof(gPreviousSpawnTrace));
	gPreviousSpawnAttempts = CCarCtrl::NumVrSpawnAttempts;
	gPreviousSpawnSuccess = CCarCtrl::NumVrSpawnSuccess;
#if (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) && defined(GTA_VR_WEAPONS)
	gPreviousTrafficJobHits = CCarCtrl::NumVrTrafficJobHits;
	gPreviousTrafficJobMisses = CCarCtrl::NumVrTrafficJobMisses;
	gPreviousTrafficJobDispatches = CCarCtrl::NumVrTrafficJobDispatches;
	gPreviousTrafficJobSkips = CCarCtrl::NumVrTrafficJobSkips;
	gPreviousTrafficCruiseEligible = CCarCtrl::NumVrTrafficCruiseEligible;
	gPreviousTrafficCruiseHits = CCarCtrl::NumVrTrafficCruiseHits;
	gPreviousTrafficCruiseMisses = CCarCtrl::NumVrTrafficCruiseMisses;
	gPreviousTrafficCruiseStale = CCarCtrl::NumVrTrafficCruiseStale;
	gPreviousCollisionFlatScopes = CPhysical::NumVrCollisionFlatScopes;
	gPreviousCollisionFlatBuilds = CPhysical::NumVrCollisionFlatBuilds;
	gPreviousCollisionFlatReuses = CPhysical::NumVrCollisionFlatReuses;
	gPreviousCollisionFlatStale = CPhysical::NumVrCollisionFlatStale;
	gPreviousCollisionFlatOverflows = CPhysical::NumVrCollisionFlatOverflows;
	gPreviousCollisionFlatItems = CPhysical::NumVrCollisionFlatItems;
	gPreviousCollisionFlatSavedNodeVisits =
		CPhysical::NumVrCollisionFlatSavedNodeVisits;
#endif
#endif
#if (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) && defined(GTA_VR_WEAPONS)
	gPreviousPhysicsDirector = QuestPhysicsDirectorGetSnapshot();
	gPreviousVehicleVisualBudget = QuestVehicleVisualBudgetGetSnapshot();
#endif
	ResetOpenPhases();
	gLogWindowStartedMs = NowMilliseconds();
	gLogWindowFrames = 0;
	rw::vulkan::setGpuFrameTimingEnabled(gProfilerEnabled ? 1 : 0);
	xrvk::setPerformanceMetricsEnabled(gProfilerEnabled);
}

bool
QuestProfilerIsEnabled(void)
{
	return gProfilerEnabled;
}

uint64
QuestProfilerNowNanoseconds(void)
{
	return NowNanoseconds();
}

void
QuestProfilerSubmitWorldSimSample(const QuestWorldSimSample &sample)
{
	if(!gProfilerEnabled)
		return;

	const float nsToMs = 1.0f/1000000.0f;
	const float worldMs = (float)sample.worldTotalNs*nsToMs;
	gFrameWorldSimMs += worldMs;
	Record(worldMs, &gWorldSimSmoothedMs, &gWorldSimMaxMs);

	float animationMs = 0.0f;
	float collisionMs = 0.0f;
	for(int i = 0; i < QUEST_WORLD_ENTITY_COUNT; i++){
		const uint64 phaseNs[QUEST_WORLD_SIM_PHASE_COUNT] = {
			sample.animationNs[i],
			sample.controlNs[i],
			sample.postponedControlNs[i],
			sample.collisionNs[i],
			sample.shiftNs[i],
			sample.transformNs[i]
		};
		for(int phase = 0; phase < QUEST_WORLD_SIM_PHASE_COUNT; phase++)
			Record((float)phaseNs[phase]*nsToMs,
				&gWorldEntityPhaseSmoothedMs[i][phase],
				&gWorldEntityPhaseMaxMs[i][phase]);
		animationMs += (float)sample.animationNs[i]*nsToMs;
		collisionMs += (float)sample.collisionNs[i]*nsToMs;
		float entityMs = (float)(
			sample.animationNs[i]+sample.controlNs[i]+
			sample.postponedControlNs[i]+sample.collisionNs[i]+
			sample.shiftNs[i]+sample.transformNs[i])*nsToMs;
		if(i == QUEST_WORLD_ENTITY_PED)
			entityMs += (float)sample.pedAttachmentNs*nsToMs;
		Record(entityMs, &gEntitySimSmoothedMs[i],
			&gEntitySimMaxMs[i]);
	}
	Record(animationMs, &gWorldAnimationSmoothedMs,
		&gWorldAnimationMaxMs);
	Record(collisionMs, &gWorldCollisionSmoothedMs,
		&gWorldCollisionMaxMs);

	gSnapshot.pedControlCalls =
		(int32)(sample.controlCalls[QUEST_WORLD_ENTITY_PED]+
			sample.postponedControlCalls[QUEST_WORLD_ENTITY_PED]);
	gSnapshot.vehicleControlCalls =
		(int32)(sample.controlCalls[QUEST_WORLD_ENTITY_VEHICLE]+
			sample.postponedControlCalls[QUEST_WORLD_ENTITY_VEHICLE]);
	gSnapshot.collisionCalls = 0;
	for(int i = 0; i < QUEST_WORLD_ENTITY_COUNT; i++)
		gSnapshot.collisionCalls += (int32)sample.collisionCalls[i];
}

void
QuestProfilerSubmitRenderEntitySample(const QuestRenderEntitySample &sample)
{
	if(!gProfilerEnabled || !gAppFrameOpen ||
	   sample.entityClass < 0 ||
	   sample.entityClass >= QUEST_RENDER_ENTITY_COUNT)
		return;

	const int entityClass = (int)sample.entityClass;
	gFrameRenderEntityNs[entityClass] += sample.totalNs;
	gFrameRenderEntityCalls[entityClass]++;
	if(sample.fadingPath){
		gFrameRenderFadingEntityNs[entityClass] += sample.totalNs;
		gFrameRenderFadingEntityCalls[entityClass]++;
	}
	if(sample.entityClass == QUEST_RENDER_ENTITY_VEHICLE){
		for(int phase = 0; phase < QUEST_VEHICLE_RENDER_PHASE_COUNT;
		    phase++)
			gFrameVehicleRenderPhaseNs[phase] +=
				sample.vehiclePhaseNs[phase];
		gFrameVehicleOccupantsSubmitted +=
			sample.vehicleOccupantsSubmitted;
	}
}

void
QuestProfilerBeginAppFrame(void)
{
	if(!gProfilerEnabled)
		return;
	rw::vulkan::resetFrameBeginStats();
	gAppFrameStartedMs = NowMilliseconds();
	gCaptureFrame = {};
	gCaptureFrame.id = ++gCaptureId;
	gCaptureFrame.startNs = NowNanoseconds();
	rw::vulkan::setGpuProfileFrame(gCaptureFrame.id,gCaptureFrame.startNs);
	const bool sampleStaticArray=gRecordingEnabled &&
		gCaptureFrame.id%StaticArrayBatch::OccupancySampleInterval==0;
	rw::vulkan::setStaticArrayResidencySampling(sampleStaticArray);
	rw::vulkan::setCrossArrayTimingSampling(sampleStaticArray);
	gCaptureFrame.intervalMs = gPreviousCaptureStartNs ?
		(double)(gCaptureFrame.startNs-gPreviousCaptureStartNs)/1000000.0 : -1.0;
	gAppFrameOpen = true;
	gVkBeginOpen = false;
	gStepOpen = false;
	gVkEndOpen = false;
	gStepEndedMs = 0.0;
	gFrameWorldSimMs = 0.0f;
	memset(gFramePhaseMs, 0, sizeof(gFramePhaseMs));
	memset(gFrameRenderEntityNs, 0, sizeof(gFrameRenderEntityNs));
	memset(gFrameRenderFadingEntityNs, 0,
		sizeof(gFrameRenderFadingEntityNs));
	memset(gFrameRenderEntityCalls, 0,
		sizeof(gFrameRenderEntityCalls));
	memset(gFrameRenderFadingEntityCalls, 0,
		sizeof(gFrameRenderFadingEntityCalls));
	memset(gFrameVehicleRenderPhaseNs, 0,
		sizeof(gFrameVehicleRenderPhaseNs));
	gFrameVehicleOccupantsSubmitted = 0;
	gFrameVisibleBuildings = 0;
	gFrameVisibleRoads = 0;
	memset(gFrameVisibleBuildingSlots, 0,
		sizeof(gFrameVisibleBuildingSlots));
	ResetOpenPhases();
}

void
QuestProfilerCancelAppFrame(void)
{
	rw::vulkan::setGpuProfileFrame(0,0);
	rw::vulkan::setStaticArrayResidencySampling(false);
	rw::vulkan::setCrossArrayTimingSampling(false);
	gAppFrameOpen = false;
	gVkBeginOpen = false;
	gStepOpen = false;
	gVkEndOpen = false;
	ResetOpenPhases();
}

void
QuestProfilerBeginVkBegin(void)
{
	if(!gProfilerEnabled || !gAppFrameOpen)
		return;
	const double now = NowMilliseconds();
	Record((float)(now-gAppFrameStartedMs), &gSnapshot.cpuPreMs,
		&gWindowPreMaxMs);
	gCaptureFrame.stages[0] = (float)(now-gAppFrameStartedMs);
	gVkBeginStartedMs = now;
	gVkBeginOpen = true;
}

void
QuestProfilerEndVkBegin(void)
{
	if(!gProfilerEnabled || !gVkBeginOpen)
		return;
	gCaptureFrame.stages[1] = (float)(NowMilliseconds()-gVkBeginStartedMs);
	Record(gCaptureFrame.stages[1],
		&gSnapshot.cpuVkBeginMs, &gWindowVkBeginMaxMs);
	gVkBeginOpen = false;
}

void
QuestProfilerBeginStep(void)
{
	if(!gProfilerEnabled || !gAppFrameOpen)
		return;
	gStepStartedMs = NowMilliseconds();
	gStepOpen = true;
}

void
QuestProfilerEndStep(void)
{
	if(!gProfilerEnabled || !gStepOpen)
		return;
	const double now = NowMilliseconds();
	Record((float)(now-gStepStartedMs), &gSnapshot.cpuStepMs,
		&gWindowStepMaxMs);
	gCaptureFrame.stages[2] = (float)(now-gStepStartedMs);
	gStepEndedMs = now;
	gStepOpen = false;
}

void
QuestProfilerBeginVkEnd(void)
{
	if(!gProfilerEnabled || !gAppFrameOpen)
		return;
	const double now = NowMilliseconds();
	if(gStepEndedMs > 0.0)
		Record((float)(now-gStepEndedMs), &gSnapshot.cpuPostMs,
			&gWindowPostMaxMs);
	if(gStepEndedMs > 0.0) gCaptureFrame.stages[3] = (float)(now-gStepEndedMs);
	gVkEndStartedMs = now;
	gVkEndOpen = true;
}

void
QuestProfilerEndVkEnd(void)
{
	if(!gProfilerEnabled || !gVkEndOpen)
		return;
	gCaptureFrame.stages[4] = (float)(NowMilliseconds()-gVkEndStartedMs);
	Record(gCaptureFrame.stages[4],
		&gSnapshot.cpuVkEndMs, &gWindowVkEndMaxMs);
	gVkEndOpen = false;
}

static int GpuPassForPhase(QuestProfilerPhase phase){
	if(phase==QUEST_PROFILER_PHASE_UI)return GpuPassProfile::Ui;
	if(phase>=QUEST_PROFILER_PHASE_RENDER_SKY && phase<=QUEST_PROFILER_PHASE_RENDER_EFFECTS)
		return int(phase)-QUEST_PROFILER_PHASE_RENDER_SKY;
	return -1;
}

void
QuestProfilerBeginPhase(QuestProfilerPhase phase)
{
	if(GpuPassForPhase(phase)>=0)rw::vulkan::flushStaticInstances();
	if(!gProfilerEnabled || !gAppFrameOpen ||
	   phase < 0 || phase >= QUEST_PROFILER_PHASE_COUNT ||
	   gPhaseOpen[phase])
		return;
	const int gpu=GpuPassForPhase(phase);
	if(gpu>=0)rw::vulkan::beginGpuProfilePass((uint32)gpu);
	gPhaseStartedMs[phase] = NowMilliseconds();
	gPhaseOpen[phase] = true;
}

void
QuestProfilerEndPhase(QuestProfilerPhase phase)
{
	if(GpuPassForPhase(phase)>=0)rw::vulkan::flushStaticInstances();
	if(!gProfilerEnabled || !gAppFrameOpen ||
	   phase < 0 || phase >= QUEST_PROFILER_PHASE_COUNT ||
	   !gPhaseOpen[phase])
		return;
	const double now = NowMilliseconds();
	const float elapsed = (float)(now-gPhaseStartedMs[phase]);
	if(elapsed >= 0.0f) gCaptureFrame.phases[phase] += elapsed;
	if(elapsed >= 0.0f && elapsed < 1000.0f)
		gFramePhaseMs[phase] += elapsed;
	gPhaseOpen[phase] = false;
	gCaptureFrame.phaseMask |= uint64(1) << phase;
	const int gpu=GpuPassForPhase(phase);
	if(gpu>=0)rw::vulkan::endGpuProfilePass((uint32)gpu);
}

void
QuestProfilerEndAppFrame(void)
{
	if(!gProfilerEnabled || !gAppFrameOpen)
		return;
	if(gStepOpen)
		QuestProfilerEndStep();
	if(gVkEndOpen)
		QuestProfilerEndVkEnd();
	const double now = NowMilliseconds();
	gSnapshot.visibleBuildings = (int32)gFrameVisibleBuildings;
	gSnapshot.visibleRoads = (int32)gFrameVisibleRoads;
	gSnapshot.activeOccluders = 0;
	gSnapshot.occlusionCullingMode = 0;
	CloseOpenPhases(now);
	for(int i = 0; i < QUEST_PROFILER_PHASE_COUNT; i++)
		Record(gFramePhaseMs[i], &gPhaseSmoothedMs[i],
			&gWindowPhaseMaxMs[i]);
	const float simOtherRaw = Max(0.0f,
		gFramePhaseMs[QUEST_PROFILER_PHASE_GAME]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_STREAMING]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_SCRIPT]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_PRE_WORLD_MISC]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_WORLD_PROCESS]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_POST_WORLD_CAMERA_FX]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_POPULATION]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_CAR]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_PARTICLE_UPDATE]);
	Record(simOtherRaw, &gSimOtherSmoothedMs,
		&gWindowSimOtherMaxMs);
	const float renderOtherRaw = Max(0.0f,
		gFramePhaseMs[QUEST_PROFILER_PHASE_WORLD_RENDER]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_SKY]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_ROADS]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_REFLECTIONS]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_WORLD]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_WATER]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_FADING]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_WEATHER]-
		gFramePhaseMs[QUEST_PROFILER_PHASE_RENDER_EFFECTS]);
	Record(renderOtherRaw, &gRenderOtherSmoothedMs,
		&gWindowRenderOtherMaxMs);
	const float nsToMs = 1.0f/1000000.0f;
	for(int entityClass = 0;
	    entityClass < QUEST_RENDER_ENTITY_COUNT;
	    entityClass++){
		Record((float)gFrameRenderEntityNs[entityClass]*nsToMs,
			&gRenderEntitySmoothedMs[entityClass],
			&gRenderEntityMaxMs[entityClass]);
		Record((float)gFrameRenderFadingEntityNs[entityClass]*nsToMs,
			&gRenderFadingEntitySmoothedMs[entityClass],
			&gRenderFadingEntityMaxMs[entityClass]);
		gSnapshot.renderEntityCalls[entityClass] =
			(int32)gFrameRenderEntityCalls[entityClass];
		gSnapshot.renderFadingEntityCalls[entityClass] =
			(int32)gFrameRenderFadingEntityCalls[entityClass];
	}
	for(int phase = 0; phase < QUEST_VEHICLE_RENDER_PHASE_COUNT;
	    phase++)
		Record((float)gFrameVehicleRenderPhaseNs[phase]*nsToMs,
			&gVehicleRenderPhaseSmoothedMs[phase],
			&gVehicleRenderPhaseMaxMs[phase]);
	gSnapshot.vehicleOccupantsSubmitted =
		(int32)gFrameVehicleOccupantsSubmitted;
	UpdatePhaseSnapshot();
	const float localCpuAppRaw =
		(float)(now-gAppFrameStartedMs);
	Record(localCpuAppRaw, &gLocalCpuAppMs, &gWindowAppMaxMs);

	xrvk::PerformanceMetrics runtime = {};
	xrvk::getPerformanceMetrics(&runtime);
	gSnapshot.frameBudgetMs =
		runtime.displayRefreshRateHz > 1.0f ?
			1000.0f/runtime.displayRefreshRateHz : 1000.0f/72.0f;
	gSnapshot.cpuAppRuntime = runtime.appCpuFrameValid;
	gSnapshot.cpuAppMs = runtime.appCpuFrameValid ?
		Smooth(gSnapshot.cpuAppMs, runtime.appCpuFrameMs) :
		gLocalCpuAppMs;
	gSnapshot.cpuUnaccountedMs = Max(0.0f,
		gLocalCpuAppMs-
		(gSnapshot.cpuPreMs+gSnapshot.cpuVkBeginMs+
		 gSnapshot.cpuStepMs+gSnapshot.cpuPostMs+
		 gSnapshot.cpuVkEndMs));

	float vulkanGpuMs = 0.0f;
	gSnapshot.gpuVulkanValid =
		rw::vulkan::getGpuFrameTimeMs(&vulkanGpuMs) != 0;
	if(gSnapshot.gpuVulkanValid)
		gSnapshot.gpuVulkanMs =
			Smooth(gSnapshot.gpuVulkanMs, vulkanGpuMs);

	gSnapshot.gpuFrameRuntime = runtime.appGpuFrameValid;
	if(runtime.appGpuFrameValid){
		gSnapshot.gpuFrameMs =
			Smooth(gSnapshot.gpuFrameMs, runtime.appGpuFrameMs);
		gSnapshot.gpuFrameValid = true;
	}else{
		gSnapshot.gpuFrameMs = gSnapshot.gpuVulkanMs;
		gSnapshot.gpuFrameValid = gSnapshot.gpuVulkanValid;
	}
	// CPU phases belong to this frame. GPU values are the latest asynchronous
	// measurements and deliberately have separate validity/scope columns.
	if(gRecordingEnabled){
		const double prepareStarted = NowMilliseconds();
		gCaptureFrame.cpuMs = localCpuAppRaw;
		gCaptureFrame.runtimeCpuMs = runtime.appCpuFrameValid ? runtime.appCpuFrameMs : -1;
		gCaptureFrame.runtimeGpuMs = runtime.appGpuFrameValid ? runtime.appGpuFrameMs : -1;
		gCaptureFrame.vulkanGpuMs = gSnapshot.gpuVulkanValid ? vulkanGpuMs : -1;
		gCaptureFrame.refreshHz = runtime.displayRefreshRateHz;
		gCaptureFrame.profilerDisplayMode = gCaptureDisplayMode;
		gCaptureFrame.replayForwardViewActive = xrvk::isReplayForwardViewActive() ? 1 : 0;
		gCaptureFrame.opaqueOrderExperimentEnabled = rw::vulkan::getOpaqueOrderEnabled() ? 1 : 0;
		gCaptureFrame.opaqueOrder = rw::vulkan::getOpaqueOrderStats();
		gCaptureFrame.renderdocCaptureActive = QuestRenderDocActive() ? 1 : 0;
		gCaptureFrame.opaqueWorldAlphaFastPathEnabled =
			rw::vulkan::getOpaqueWorldAlphaFastPathEnabled() ? 1 : 0;
		static_assert(questperf::GpuPassCount==GpuPassProfile::Count,"GPU capture/backend pass count");
		static_assert(GpuPassProfile::SampleInterval==8,"GPU capture sampling metadata");
		static_assert(QUEST_PROFILER_PHASE_RENDER_EFFECTS-QUEST_PROFILER_PHASE_RENDER_SKY==GpuPassProfile::Effects-GpuPassProfile::Sky,"CPU/GPU pass mapping");
		GpuPassProfile::Result passes;
		if(rw::vulkan::getGpuPassProfile(&passes)){
			gCaptureFrame.gpu.frameId=passes.frameId;gCaptureFrame.gpu.startNs=passes.startNs;
			gCaptureFrame.gpu.geometry=passes.geometry;
			gCaptureFrame.gpu.mask=passes.mask;gCaptureFrame.gpu.status=passes.status;gCaptureFrame.gpu.frameMs=passes.frameMs;
			for(unsigned i=0;i<questperf::GpuPassCount;++i){gCaptureFrame.gpu.ms[i]=passes.ms[i];gCaptureFrame.gpu.draws[i]=passes.draws[i];}
		}
		gCaptureFrame.lodFadeTransitionEnabled=VrWorldLod::FadeTransitions()?1:0;
		gCaptureFrame.fxaaIntegerSamplingEnabled=rw::vulkan::getFxaaIntegerStencilEnabled()?1:0;
		gCaptureFrame.fxaaIntegerSamplingActive=rw::vulkan::getFxaaIntegerStencilActive()?1:0;
		gCaptureFrame.worldLodMode = VrWorldLod::Mode();
		gCaptureFrame.worldLod = VrWorldLod::GetStats();
		gCaptureFrame.worldOcclusionEnabled=rw::vulkan::getWorldOcclusionEnabled()?1:0;
		gCaptureFrame.worldOcclusion=rw::vulkan::getWorldOcclusionStats();
		gCaptureFrame.worldBackfaceEnabled=rw::vulkan::getWorldBackfaceEnabled()?1:0;
		gCaptureFrame.worldBackface=rw::vulkan::getWorldBackfaceStats();
		gCaptureFrame.staticInstancesEnabled = rw::vulkan::getStaticInstancesEnabled()?1:0;
		gCaptureFrame.staticInstances = rw::vulkan::getStaticInstancesStats();
		gCaptureFrame.staticArrayBatchEnabled = rw::vulkan::getStaticArrayBatchEnabled()?1:0;
		gCaptureFrame.staticArrayBatch = rw::vulkan::getStaticArrayBatchStats();
		if(gCaptureFrame.id%StaticArrayBatch::OccupancySampleInterval==0)
			rw::vulkan::getStaticArrayOccupancy(gCaptureFrame.staticArrayOccupancy);
		if(gCaptureFrame.staticArrayOccupancy.sampled)
			rw::vulkan::getStaticArrayResidencyStats(gCaptureFrame.staticArrayResidency);
		gCaptureFrame.staticReuse = rw::vulkan::getStaticReuseStats();
		gCaptureFrame.opaqueMeshBatchEnabled = rw::vulkan::getOpaqueMeshBatchEnabled() ? 1 : 0;
		gCaptureFrame.opaqueMeshBatch = rw::vulkan::getOpaqueMeshBatchStats();
		gCaptureFrame.alphaBound = rw::vulkan::getAlphaBoundStats();
		gCaptureFrame.maskedAlphaPassSkipEnabled = rw::vulkan::getMaskedAlphaPassSkipEnabled() ? 1 : 0;
		gCaptureFrame.classicFoliageCutoutEnabled = rw::vulkan::getClassicFoliageCutoutEnabled() ? 1 : 0;
		rw::vulkan::FrameBeginStats begin = {};
		if(rw::vulkan::getFrameBeginStats(&begin)){
			gCaptureFrame.begin.valid = 1;
			gCaptureFrame.atomicSubmission = rw::vulkan::getAtomicSubmissionStats();
			gCaptureFrame.begin.totalMs = begin.totalMs;
			gCaptureFrame.begin.pipelineMs = begin.pipelineMs;
			gCaptureFrame.begin.fenceWaitMs = begin.fenceWaitMs;
			gCaptureFrame.begin.timestampMs = begin.timestampMs;
			gCaptureFrame.begin.retirementMs = begin.retirementMs;
			gCaptureFrame.begin.setupMs = begin.setupMs;
			gCaptureFrame.begin.wristMs = begin.wristMs;
			gCaptureFrame.begin.pipelineRequests = begin.pipelineRequests;
			gCaptureFrame.begin.pipelinesCreated = begin.pipelinesCreated;
			gCaptureFrame.begin.pipelineFailures = begin.pipelineFailures;
			gCaptureFrame.begin.retiredBuffers = begin.retiredBuffers;
			gCaptureFrame.begin.retiredImages = begin.retiredImages;
			gCaptureFrame.begin.retiredDescriptors = begin.retiredDescriptors;
			gCaptureFrame.begin.uploadCommands = begin.uploadCommands;
			gCaptureFrame.begin.framebufferCreated = begin.framebufferCreated;
			gCaptureFrame.begin.lastPipelineKey = begin.lastPipelineKey;
		}
		for(int category = 0; category < ModelSets::MODEL_CATEGORY_COUNT; ++category)
			gCaptureFrame.activeModels[category] = (int)ModelSets::GetActiveForCategory((ModelSets::eModelCategory)category);
		gCaptureFrame.requestedModel = (int)ModelSets::GetRequested();
		xrvk::RenderScaleStatus captureScale = {};
		if(xrvk::getRenderScaleStatus(&captureScale)){
			gCaptureFrame.width = (int)captureScale.actualWidth;
			gCaptureFrame.height = (int)captureScale.actualHeight;
			gCaptureFrame.renderScale = captureScale.effectivePercent;
		}
		memcpy(gCaptureFrame.renderCalls, gFrameRenderEntityCalls, sizeof(gFrameRenderEntityCalls));
		gCaptureFrame.player = CapturePlayer();
		gCaptureFrame.weaponUses = gPlayerWeaponUses;
		gPlayerWeaponUses = 0;
		gCaptureFrame.events = gCaptureEvents.Update(gCaptureFrame.player, gCaptureFrame.weaponUses);
		gCaptureFrame.stages[5] = (float)(NowMilliseconds()-prepareStarted);
		SimulationReplayObserveFrame(gCaptureFrame.startNs,gCaptureFrame.intervalMs);
		gCaptureWriter.Submit(gCaptureFrame);
		gPreviousCaptureStartNs = gCaptureFrame.startNs;
	}

	gLogWindowFrames++;
	if(now-gLogWindowStartedMs >= 1000.0){
		const float fps = gLogWindowFrames*1000.0f/
			(float)(now-gLogWindowStartedMs);
		gSnapshot.appFps = fps;
		SampleDiagnostics();
		gSnapshot.cpuAppMaxMs = gWindowAppMaxMs;
		gSnapshot.cpuPreMaxMs = gWindowPreMaxMs;
		gSnapshot.cpuVkBeginMaxMs = gWindowVkBeginMaxMs;
		gSnapshot.cpuStepMaxMs = gWindowStepMaxMs;
		gSnapshot.cpuPostMaxMs = gWindowPostMaxMs;
		gSnapshot.cpuVkEndMaxMs = gWindowVkEndMaxMs;
		UpdatePhaseMaximumSnapshot();
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestPerf CPU_APP=%.2fms MAX=%.2fms(%s) "
			"PRE=%.2f/%.2f VK_BEGIN=%.2f/%.2f "
			"STEP=%.2f/%.2f POST=%.2f/%.2f "
			"VK_END=%.2f/%.2f GAP=%.2f "
			"GPU=%.2fms(%s) GPU_VK=%.2fms FPS=%.1f BUDGET=%.2fms",
			gSnapshot.cpuAppMs,
			gSnapshot.cpuAppMaxMs,
			gSnapshot.cpuAppRuntime ? "META" : "LOCAL",
			gSnapshot.cpuPreMs, gSnapshot.cpuPreMaxMs,
			gSnapshot.cpuVkBeginMs, gSnapshot.cpuVkBeginMaxMs,
			gSnapshot.cpuStepMs,
			gSnapshot.cpuStepMaxMs,
			gSnapshot.cpuPostMs, gSnapshot.cpuPostMaxMs,
			gSnapshot.cpuVkEndMs, gSnapshot.cpuVkEndMaxMs,
			gSnapshot.cpuUnaccountedMs,
			gSnapshot.gpuFrameValid ? gSnapshot.gpuFrameMs : -1.0f,
			gSnapshot.gpuFrameRuntime ? "META" :
				(gSnapshot.gpuVulkanValid ? "VK" : "NA"),
			gSnapshot.gpuVulkanValid ?
				gSnapshot.gpuVulkanMs : -1.0f,
			fps, gSnapshot.frameBudgetMs);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"Traffic want=%.1f served=%.1f amb=%d pursuit=%d proxy=%d "
			"pending=%d debris=%d stalled=%d pool=%d/%d ped=%d/%d "
			"spawn=%d ok=%d deny=%d top=%d:%d",
			gSnapshot.trafficDesired, gSnapshot.trafficServed,
			gSnapshot.trafficAmbient, gSnapshot.trafficPursuit,
			gSnapshot.trafficProxies, gSnapshot.trafficPending,
			gSnapshot.trafficDebris, gSnapshot.trafficStalled,
			gSnapshot.vehiclePoolUsed, gSnapshot.vehiclePoolSize,
			gSnapshot.pedPoolUsed, gSnapshot.pedPoolSize,
			gSnapshot.spawnAttemptsPerSecond,
			gSnapshot.spawnSuccessPerSecond,
			gSnapshot.spawnDeniedPerSecond,
			gSnapshot.spawnTopDenyReason,
			gSnapshot.spawnTopDenyCount);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"TrafficJob dispatch=%d skip=%d hit=%d miss=%d "
			"worker=%.3f/%.3fms build=%.3f/%.3fms",
			gSnapshot.trafficJobDispatchesPerSecond,
			gSnapshot.trafficJobSkipsPerSecond,
			gSnapshot.trafficJobHitsPerSecond,
			gSnapshot.trafficJobMissesPerSecond,
			gSnapshot.trafficJobMs,
			gSnapshot.trafficJobMaxMs,
			gSnapshot.trafficJobBuildMs,
			gSnapshot.trafficJobBuildMaxMs);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"TrafficCruise eligible=%d hit=%d miss=%d stale=%d",
			gSnapshot.trafficCruiseEligiblePerSecond,
			gSnapshot.trafficCruiseHitsPerSecond,
			gSnapshot.trafficCruiseMissesPerSecond,
			gSnapshot.trafficCruiseStalePerSecond);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"CollisionFlat scope=%d build=%d reuse=%d stale=%d "
			"overflow=%d items=%d saved=%d",
			gSnapshot.collisionFlatScopesPerSecond,
			gSnapshot.collisionFlatBuildsPerSecond,
			gSnapshot.collisionFlatReusesPerSecond,
			gSnapshot.collisionFlatStalePerSecond,
			gSnapshot.collisionFlatOverflowsPerSecond,
			gSnapshot.collisionFlatItemsPerSecond,
			gSnapshot.collisionFlatSavedNodeVisitsPerSecond);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"PhysicsDirector mode=%d tiers=%d/%d/%d/%d "
			"check=%d simple=%d skip=%d nodes=%d cand=%d pair=%d "
			"col=%d wheel=%d tri=%d step=%d+%d retry=%d "
			"manifold=%d remove=%d/%.3fms classify=%.3fms",
			gSnapshot.physicsDirectorMode,
			gSnapshot.physicsFull, gSnapshot.physicsReduced,
			gSnapshot.physicsRail, gSnapshot.physicsProxy,
			gSnapshot.physicsCheckCollisionPerSecond,
			gSnapshot.physicsCheckSimplePerSecond,
			gSnapshot.physicsSimpleSkippedPerSecond,
			gSnapshot.physicsSectorNodesPerSecond,
			gSnapshot.physicsBroadphaseCandidatesPerSecond,
			gSnapshot.physicsPairsAfterFilteringPerSecond,
			gSnapshot.physicsProcessColModelsPerSecond,
			gSnapshot.physicsWheelLineTestsPerSecond,
			gSnapshot.physicsTriangleTestsPerSecond,
			gSnapshot.physicsSubstepsPerSecond,
			gSnapshot.physicsExtraSubstepsPerSecond,
			gSnapshot.physicsRetryPassesPerSecond,
			gSnapshot.physicsContactManifoldsPerSecond,
			gSnapshot.physicsRemoveAndAddPerSecond,
			gSnapshot.physicsRemoveAndAddMs,
			gSnapshot.physicsClassifyMs);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"PhysicsV2 preset=%d level=%d budget=%.2fms managed=%.3f/%.3fms "
			"rail col=%d/%d ai=%d/%d proxy col=%d/%d ai=%d/%d "
			"promote=%d/%d/%d adapt=%d/%d work=%.3f/%.3fms remove_skip=%d",
			gSnapshot.physicsDirectorPreset,
			gSnapshot.physicsAdaptiveLevel,
			gSnapshot.physicsBudgetMs,
			gSnapshot.physicsManagedFrameMs,
			gSnapshot.physicsManagedAverageMs,
			gSnapshot.physicsRailCollisionRunsPerSecond,
			gSnapshot.physicsRailCollisionSkipsPerSecond,
			gSnapshot.physicsRailAiRunsPerSecond,
			gSnapshot.physicsRailAiSkipsPerSecond,
			gSnapshot.physicsProxyCollisionRunsPerSecond,
			gSnapshot.physicsProxyCollisionSkipsPerSecond,
			gSnapshot.physicsProxyAiRunsPerSecond,
			gSnapshot.physicsProxyAiSkipsPerSecond,
			gSnapshot.physicsSafetyPromotionsPerSecond,
			gSnapshot.physicsImminentPromotionsPerSecond,
			gSnapshot.physicsContactPromotionsPerSecond,
			gSnapshot.physicsAdaptiveEscalationsPerSecond,
			gSnapshot.physicsAdaptiveRelaxationsPerSecond,
			gSnapshot.physicsManagedSimpleCollisionMs,
			gSnapshot.physicsManagedAiMs,
			gSnapshot.physicsRemoveAndAddSkippedPerSecond);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"VehicleVisual mode=%d VHI=%d VLO=%d SKIPPED=%d OCC_SKIP=%d",
			gSnapshot.vehicleVisualBudgetMode,
			gSnapshot.vehicleVisualHighPerSecond,
			gSnapshot.vehicleVisualVloPerSecond,
			gSnapshot.vehicleVisualAtomicsSkippedPerSecond,
			gSnapshot.vehicleVisualOccupantsSkippedPerSecond);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"OpenXR performance supported=%d CPU=%d/%d GPU=%d/%d",
			xrvk::isPerformanceModeSupported() ? 1 : 0,
			xrvk::getPerformanceMode(),
			xrvk::getActivePerformanceMode(),
			xrvk::getGpuPerformanceMode(),
			xrvk::getActiveGpuPerformanceMode());
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"RenderScale request=%d selected=%d effective=%.2f%% "
			"actual=%dx%d recommended=%dx%d max=%dx%d fallback=%s "
			"previous=%d->%d/%s",
			gSnapshot.renderScaleRequestedPercent,
			gSnapshot.renderScaleSelectedPresetPercent,
			gSnapshot.renderScaleEffectivePercent,
			gSnapshot.renderScaleActualWidth,
			gSnapshot.renderScaleActualHeight,
			gSnapshot.renderScaleRecommendedWidth,
			gSnapshot.renderScaleRecommendedHeight,
			gSnapshot.renderScaleRuntimeMaxWidth,
			gSnapshot.renderScaleRuntimeMaxHeight,
			xrvk::getRenderScaleFallbackReasonName(
				gSnapshot.renderScaleFallbackReason),
			gSnapshot.renderScalePreviousFallbackRequest,
			gSnapshot.renderScalePreviousFallbackPercent,
			xrvk::getRenderScaleFallbackReasonName(
				gSnapshot.renderScalePreviousFallbackReason));
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestPerfPhases GAME=%.2f/%.2f "
			"STREAM=%.2f/%.2f SIM_OTHER=%.2f/%.2f "
			"AUDIO=%.2f/%.2f LIST=%.2f/%.2f "
			"PRE_RENDER=%.2f/%.2f SETUP=%.2f/%.2f "
			"WORLD_RENDER=%.2f/%.2f UI=%.2f/%.2f",
			gSnapshot.cpuGameMs, gSnapshot.cpuGameMaxMs,
			gSnapshot.cpuStreamingMs,
			gSnapshot.cpuStreamingMaxMs,
			gSnapshot.cpuSimOtherMs,
			gSnapshot.cpuSimOtherMaxMs,
			gSnapshot.cpuAudioMs, gSnapshot.cpuAudioMaxMs,
			gSnapshot.cpuWorldListMs,
			gSnapshot.cpuWorldListMaxMs,
			gSnapshot.cpuPreRenderMs,
			gSnapshot.cpuPreRenderMaxMs,
			gSnapshot.cpuSceneSetupMs,
			gSnapshot.cpuSceneSetupMaxMs,
			gSnapshot.cpuWorldRenderMs,
			gSnapshot.cpuWorldRenderMaxMs,
			gSnapshot.cpuUiMs, gSnapshot.cpuUiMaxMs);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestGameSplit SCRIPT=%.2f/%.2f PRE_MISC=%.2f/%.2f "
			"WORLD=%.2f/%.2f POST_FX=%.2f/%.2f RESIDUAL=%.2f/%.2f",
			gSnapshot.cpuScriptMs, gSnapshot.cpuScriptMaxMs,
			gSnapshot.cpuPreWorldMiscMs,
			gSnapshot.cpuPreWorldMiscMaxMs,
			gSnapshot.cpuWorldProcessMs,
			gSnapshot.cpuWorldProcessMaxMs,
			gSnapshot.cpuPostWorldCameraFxMs,
			gSnapshot.cpuPostWorldCameraFxMaxMs,
			gSnapshot.cpuSimOtherMs,
			gSnapshot.cpuSimOtherMaxMs);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestWorldSim TOTAL=%.2f/%.2f PED=%.2f/%.2f "
			"VEH=%.2f/%.2f OBJ=%.2f/%.2f ANI=%.2f/%.2f "
			"COL=%.2f/%.2f CALLS=%d/%d/%d",
			gSnapshot.cpuWorldSimMs, gSnapshot.cpuWorldSimMaxMs,
			gSnapshot.cpuPedSimMs, gSnapshot.cpuPedSimMaxMs,
			gSnapshot.cpuVehicleSimMs, gSnapshot.cpuVehicleSimMaxMs,
			gSnapshot.cpuObjectSimMs, gSnapshot.cpuObjectSimMaxMs,
			gSnapshot.cpuWorldAnimationMs,
			gSnapshot.cpuWorldAnimationMaxMs,
			gSnapshot.cpuWorldCollisionMs,
			gSnapshot.cpuWorldCollisionMaxMs,
			gSnapshot.pedControlCalls,
			gSnapshot.vehicleControlCalls,
			gSnapshot.collisionCalls);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestRender SKY=%.2f/%.2f ROAD=%.2f/%.2f "
			"REFL=%.2f/%.2f WORLD=%.2f/%.2f WATER=%.2f/%.2f "
			"FADE=%.2f/%.2f WEATHER=%.2f/%.2f FX=%.2f/%.2f "
			"OTHER=%.2f/%.2f",
			gSnapshot.cpuRenderSkyMs, gSnapshot.cpuRenderSkyMaxMs,
			gSnapshot.cpuRenderRoadsMs, gSnapshot.cpuRenderRoadsMaxMs,
			gSnapshot.cpuRenderReflectionsMs,
			gSnapshot.cpuRenderReflectionsMaxMs,
			gSnapshot.cpuRenderWorldMs, gSnapshot.cpuRenderWorldMaxMs,
			gSnapshot.cpuRenderWaterMs, gSnapshot.cpuRenderWaterMaxMs,
			gSnapshot.cpuRenderFadingMs, gSnapshot.cpuRenderFadingMaxMs,
			gSnapshot.cpuRenderWeatherMs, gSnapshot.cpuRenderWeatherMaxMs,
			gSnapshot.cpuRenderEffectsMs, gSnapshot.cpuRenderEffectsMaxMs,
			gSnapshot.cpuRenderOtherMs, gSnapshot.cpuRenderOtherMaxMs);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestRenderEntity V=%.2f/%d P=%.2f/%d S=%.2f/%d "
			"FV=%.2f/%d FP=%.2f/%d FS=%.2f/%d",
			gSnapshot.cpuRenderEntityMs[QUEST_RENDER_ENTITY_VEHICLE],
			gSnapshot.renderEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
			gSnapshot.cpuRenderEntityMs[QUEST_RENDER_ENTITY_PED],
			gSnapshot.renderEntityCalls[QUEST_RENDER_ENTITY_PED],
			gSnapshot.cpuRenderEntityMs[QUEST_RENDER_ENTITY_STATIC],
			gSnapshot.renderEntityCalls[QUEST_RENDER_ENTITY_STATIC],
			gSnapshot.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_VEHICLE],
			gSnapshot.renderFadingEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
			gSnapshot.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_PED],
			gSnapshot.renderFadingEntityCalls[QUEST_RENDER_ENTITY_PED],
			gSnapshot.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_STATIC],
			gSnapshot.renderFadingEntityCalls[QUEST_RENDER_ENTITY_STATIC]);
		if(gRecordingEnabled) __android_log_print(ANDROID_LOG_INFO, "QuestPerf",
			"QuestRenderVehicle LIGHT=%.2f OCC=%.2f BODY=%.2f "
			"ALPHA=%.2f OCC_N=%d",
			gSnapshot.cpuVehicleRenderPhaseMs
				[QUEST_VEHICLE_RENDER_PHASE_LIGHTING],
			gSnapshot.cpuVehicleRenderPhaseMs
				[QUEST_VEHICLE_RENDER_PHASE_OCCUPANTS],
			gSnapshot.cpuVehicleRenderPhaseMs
				[QUEST_VEHICLE_RENDER_PHASE_BODY_SUBMIT],
			gSnapshot.cpuVehicleRenderPhaseMs
				[QUEST_VEHICLE_RENDER_PHASE_ALPHA_ATOMICS],
			gSnapshot.vehicleOccupantsSubmitted);
		if(gLogFile != nil){
			fprintf(gLogFile,
				"%.3f,%.2f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,",
				now/1000.0, fps,
				gSnapshot.cpuAppMs, gSnapshot.cpuAppMaxMs,
				gSnapshot.cpuPreMs, gSnapshot.cpuPreMaxMs,
				gSnapshot.cpuVkBeginMs,
				gSnapshot.cpuVkBeginMaxMs,
				gSnapshot.cpuStepMs, gSnapshot.cpuStepMaxMs,
				gSnapshot.cpuPostMs, gSnapshot.cpuPostMaxMs,
				gSnapshot.cpuVkEndMs, gSnapshot.cpuVkEndMaxMs,
				gSnapshot.cpuUnaccountedMs,
				gSnapshot.gpuFrameValid ?
					gSnapshot.gpuFrameMs : -1.0f,
				gSnapshot.gpuVulkanValid ?
					gSnapshot.gpuVulkanMs : -1.0f,
				gSnapshot.frameBudgetMs,
				gSnapshot.cpuGameMs,
				gSnapshot.cpuGameMaxMs,
				gSnapshot.cpuStreamingMs,
				gSnapshot.cpuStreamingMaxMs,
				gSnapshot.cpuScriptMs,
				gSnapshot.cpuScriptMaxMs,
				gSnapshot.cpuPreWorldMiscMs,
				gSnapshot.cpuPreWorldMiscMaxMs,
				gSnapshot.cpuWorldProcessMs,
				gSnapshot.cpuWorldProcessMaxMs,
				gSnapshot.cpuPostWorldCameraFxMs,
				gSnapshot.cpuPostWorldCameraFxMaxMs,
				gSnapshot.cpuSimOtherMs,
				gSnapshot.cpuSimOtherMaxMs,
				gSnapshot.cpuAudioMs,
				gSnapshot.cpuAudioMaxMs,
				gSnapshot.cpuWorldListMs,
				gSnapshot.cpuWorldListMaxMs,
				gSnapshot.cpuPreRenderMs,
				gSnapshot.cpuPreRenderMaxMs,
				gSnapshot.cpuSceneSetupMs,
				gSnapshot.cpuSceneSetupMaxMs,
				gSnapshot.cpuWorldRenderMs,
				gSnapshot.cpuWorldRenderMaxMs,
				gSnapshot.cpuUiMs,
				gSnapshot.cpuUiMaxMs);
			fprintf(gLogFile,
				"%.3f,%.3f,%.3f,%.3f,%d,%d,%llu,%llu,%d,%d,"
				"%d,%d,%d,%.3f,%d,"
				"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.3f,%.3f,%d,%d,%d,%d,"
				"%d,%d,%d,%d,%.3f,%.3f,%d,%d,%d,%d,%d,"
				"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,"
				"%d,%d,",
				gSnapshot.cpuPopulationMs,
				gSnapshot.cpuPopulationMaxMs,
				gSnapshot.cpuCarMs, gSnapshot.cpuCarMaxMs,
				gSnapshot.streamingRequested,
				gSnapshot.streamingPriority,
				(unsigned long long)gSnapshot.streamingMemoryUsed,
				(unsigned long long)gSnapshot.streamingMemoryAvailable,
				gSnapshot.streamingVehiclesLoaded,
				gSnapshot.streamingPedsLoaded,
				gSnapshot.pedTrafficPercent,
				gSnapshot.carTrafficPercent,
				gSnapshot.ambientPeds,
				gSnapshot.targetAmbientPeds,
				gSnapshot.ambientPedCap,
				gSnapshot.pedPoolUsed, gSnapshot.pedPoolSize,
				gSnapshot.vehiclePoolUsed, gSnapshot.vehiclePoolSize,
				gSnapshot.objectPoolUsed, gSnapshot.objectPoolSize,
				gSnapshot.visibleEntities, gSnapshot.invisibleEntities,
				gSnapshot.visibleBuildings, gSnapshot.visibleRoads,
				gSnapshot.activeOccluders,
				gSnapshot.occlusionCullingMode,
				gSnapshot.trafficDesired, gSnapshot.trafficServed,
				gSnapshot.trafficAmbient, gSnapshot.trafficPursuit,
				gSnapshot.trafficProxies, gSnapshot.trafficPending,
				gSnapshot.trafficDebris, gSnapshot.trafficStalled,
				gSnapshot.trafficScavenged,
				gSnapshot.trafficPoolReserveBlocks,
				gSnapshot.trafficDirectorMs,
				gSnapshot.trafficDirectorMaxMs,
				gSnapshot.spawnAttemptsPerSecond,
				gSnapshot.spawnSuccessPerSecond,
				gSnapshot.spawnDeniedPerSecond,
				gSnapshot.spawnTopDenyReason,
				gSnapshot.spawnTopDenyCount,
				gSnapshot.spawnReasonPerSecond[0],
				gSnapshot.spawnReasonPerSecond[1],
				gSnapshot.spawnReasonPerSecond[2],
				gSnapshot.spawnReasonPerSecond[3],
				gSnapshot.spawnReasonPerSecond[4],
				gSnapshot.spawnReasonPerSecond[5],
				gSnapshot.spawnReasonPerSecond[6],
				gSnapshot.spawnReasonPerSecond[7],
				gSnapshot.spawnReasonPerSecond[8],
				gSnapshot.spawnReasonPerSecond[9],
				gSnapshot.spawnReasonPerSecond[10],
				gSnapshot.spawnReasonPerSecond[11],
				gSnapshot.spawnReasonPerSecond[12],
				gSnapshot.spawnReasonPerSecond[13],
				gSnapshot.spawnReasonPerSecond[14],
				gSnapshot.spawnReasonPerSecond[15]);
			fprintf(gLogFile,
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,"
				"%.3f,%.3f,%.3f,%.3f,%d,%d,",
				gSnapshot.cpuWorldSimMs,
				gSnapshot.cpuWorldSimMaxMs,
				gSnapshot.cpuPedSimMs,
				gSnapshot.cpuPedSimMaxMs,
				gSnapshot.cpuVehicleSimMs,
				gSnapshot.cpuVehicleSimMaxMs,
				gSnapshot.cpuObjectSimMs,
				gSnapshot.cpuObjectSimMaxMs,
				gSnapshot.cpuWorldAnimationMs,
				gSnapshot.cpuWorldAnimationMaxMs,
				gSnapshot.cpuWorldCollisionMs,
				gSnapshot.cpuWorldCollisionMaxMs,
				gSnapshot.pedControlCalls,
				gSnapshot.vehicleControlCalls,
				gSnapshot.collisionCalls,
				gSnapshot.entryInfoPoolUsed,
				gSnapshot.entryInfoPoolSize,
				gSnapshot.cpuParticleUpdateMs,
				gSnapshot.cpuParticleUpdateMaxMs,
				gSnapshot.cpuParticleRenderMs,
				gSnapshot.cpuParticleRenderMaxMs,
				gSnapshot.particleActive,
				gSnapshot.heliDustActive);
			fprintf(gLogFile,
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,",
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_ANIMATION],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_ANIMATION],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_COLLISION],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_COLLISION],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_SHIFT],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_SHIFT],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_TRANSFORM],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_PED][QUEST_WORLD_SIM_PHASE_TRANSFORM],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_ANIMATION],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_ANIMATION],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_COLLISION],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_COLLISION],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_SHIFT],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_SHIFT],
				gSnapshot.cpuWorldEntityPhaseMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_TRANSFORM],
				gSnapshot.cpuWorldEntityPhaseMaxMs
					[QUEST_WORLD_ENTITY_VEHICLE][QUEST_WORLD_SIM_PHASE_TRANSFORM]);
			fprintf(gLogFile, "%d,%d,%.3f,%.3f,",
				gSnapshot.trafficJobHitsPerSecond,
				gSnapshot.trafficJobMissesPerSecond,
				gSnapshot.trafficJobMs,
				gSnapshot.trafficJobMaxMs);
			fprintf(gLogFile,
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%.3f,%.3f,",
				gSnapshot.cpuRenderSkyMs,
				gSnapshot.cpuRenderSkyMaxMs,
				gSnapshot.cpuRenderRoadsMs,
				gSnapshot.cpuRenderRoadsMaxMs,
				gSnapshot.cpuRenderReflectionsMs,
				gSnapshot.cpuRenderReflectionsMaxMs,
				gSnapshot.cpuRenderWorldMs,
				gSnapshot.cpuRenderWorldMaxMs,
				gSnapshot.cpuRenderWaterMs,
				gSnapshot.cpuRenderWaterMaxMs,
				gSnapshot.cpuRenderFadingMs,
				gSnapshot.cpuRenderFadingMaxMs,
				gSnapshot.cpuRenderWeatherMs,
				gSnapshot.cpuRenderWeatherMaxMs,
				gSnapshot.cpuRenderEffectsMs,
				gSnapshot.cpuRenderEffectsMaxMs,
				gSnapshot.cpuRenderOtherMs,
				gSnapshot.cpuRenderOtherMaxMs);
			fprintf(gLogFile, "%d,%d,%.3f,%.3f,",
				gSnapshot.trafficJobDispatchesPerSecond,
				gSnapshot.trafficJobSkipsPerSecond,
				gSnapshot.trafficJobBuildMs,
				gSnapshot.trafficJobBuildMaxMs);
			fprintf(gLogFile,
				"%.3f,%.3f,%d,%.3f,%.3f,%d,%.3f,%.3f,%d,"
				"%.3f,%.3f,%d,%.3f,%.3f,%d,%.3f,%.3f,%d,"
				"%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
				"%d,%d,%d,%d,%d,%d,%d,",
				gSnapshot.cpuRenderEntityMs[QUEST_RENDER_ENTITY_VEHICLE],
				gSnapshot.cpuRenderEntityMaxMs[QUEST_RENDER_ENTITY_VEHICLE],
				gSnapshot.renderEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
				gSnapshot.cpuRenderEntityMs[QUEST_RENDER_ENTITY_PED],
				gSnapshot.cpuRenderEntityMaxMs[QUEST_RENDER_ENTITY_PED],
				gSnapshot.renderEntityCalls[QUEST_RENDER_ENTITY_PED],
				gSnapshot.cpuRenderEntityMs[QUEST_RENDER_ENTITY_STATIC],
				gSnapshot.cpuRenderEntityMaxMs[QUEST_RENDER_ENTITY_STATIC],
				gSnapshot.renderEntityCalls[QUEST_RENDER_ENTITY_STATIC],
				gSnapshot.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_VEHICLE],
				gSnapshot.cpuRenderFadingEntityMaxMs[QUEST_RENDER_ENTITY_VEHICLE],
				gSnapshot.renderFadingEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
				gSnapshot.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_PED],
				gSnapshot.cpuRenderFadingEntityMaxMs[QUEST_RENDER_ENTITY_PED],
				gSnapshot.renderFadingEntityCalls[QUEST_RENDER_ENTITY_PED],
				gSnapshot.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_STATIC],
				gSnapshot.cpuRenderFadingEntityMaxMs[QUEST_RENDER_ENTITY_STATIC],
				gSnapshot.renderFadingEntityCalls[QUEST_RENDER_ENTITY_STATIC],
				gSnapshot.cpuVehicleRenderPhaseMs
					[QUEST_VEHICLE_RENDER_PHASE_LIGHTING],
				gSnapshot.cpuVehicleRenderPhaseMaxMs
					[QUEST_VEHICLE_RENDER_PHASE_LIGHTING],
				gSnapshot.cpuVehicleRenderPhaseMs
					[QUEST_VEHICLE_RENDER_PHASE_OCCUPANTS],
				gSnapshot.cpuVehicleRenderPhaseMaxMs
					[QUEST_VEHICLE_RENDER_PHASE_OCCUPANTS],
				gSnapshot.cpuVehicleRenderPhaseMs
					[QUEST_VEHICLE_RENDER_PHASE_BODY_SUBMIT],
				gSnapshot.cpuVehicleRenderPhaseMaxMs
					[QUEST_VEHICLE_RENDER_PHASE_BODY_SUBMIT],
				gSnapshot.cpuVehicleRenderPhaseMs
					[QUEST_VEHICLE_RENDER_PHASE_ALPHA_ATOMICS],
				gSnapshot.cpuVehicleRenderPhaseMaxMs
					[QUEST_VEHICLE_RENDER_PHASE_ALPHA_ATOMICS],
				gSnapshot.vehicleOccupantsSubmitted,
				xrvk::getPerformanceMode(),
				xrvk::getActivePerformanceMode(),
				xrvk::isPerformanceModeSupported() ? 1 : 0,
				xrvk::isPerformanceBoostBlocked() ? 1 : 0,
				xrvk::getGpuPerformanceMode(),
				xrvk::getActiveGpuPerformanceMode());
			fprintf(gLogFile, "%d,%d,%d,%d,",
				gSnapshot.trafficCruiseEligiblePerSecond,
				gSnapshot.trafficCruiseHitsPerSecond,
				gSnapshot.trafficCruiseMissesPerSecond,
				gSnapshot.trafficCruiseStalePerSecond);
			fprintf(gLogFile, "%d,%d,%d,%d,%d,%d,%d,",
				gSnapshot.collisionFlatScopesPerSecond,
				gSnapshot.collisionFlatBuildsPerSecond,
				gSnapshot.collisionFlatReusesPerSecond,
				gSnapshot.collisionFlatStalePerSecond,
				gSnapshot.collisionFlatOverflowsPerSecond,
				gSnapshot.collisionFlatItemsPerSecond,
				gSnapshot.collisionFlatSavedNodeVisitsPerSecond);
			fprintf(gLogFile,
				"%d,%d,%d,%d,%d,%d,%d,%.3f,"
				"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.3f,",
				gSnapshot.physicsDirectorMode,
				gSnapshot.physicsFull,
				gSnapshot.physicsReduced,
				gSnapshot.physicsRail,
				gSnapshot.physicsProxy,
				gSnapshot.physicsTracked,
				gSnapshot.physicsOverflow,
				gSnapshot.physicsClassifyMs,
				gSnapshot.physicsCheckCollisionPerSecond,
				gSnapshot.physicsCheckSimplePerSecond,
				gSnapshot.physicsSimpleSkippedPerSecond,
				gSnapshot.physicsSectorNodesPerSecond,
				gSnapshot.physicsBroadphaseCandidatesPerSecond,
				gSnapshot.physicsPairsAfterFilteringPerSecond,
				gSnapshot.physicsProcessColModelsPerSecond,
				gSnapshot.physicsWheelLineTestsPerSecond,
				gSnapshot.physicsTriangleTestsPerSecond,
				gSnapshot.physicsSubstepsPerSecond,
				gSnapshot.physicsExtraSubstepsPerSecond,
				gSnapshot.physicsRetryPassesPerSecond,
				gSnapshot.physicsContactManifoldsPerSecond,
				gSnapshot.physicsRemoveAndAddPerSecond,
				gSnapshot.physicsRemoveAndAddMs);
			fprintf(gLogFile,
				"%d,%d,%.3f,%.3f,%.3f,"
				"%d,%d,%d,%d,%d,%d,%d,%d,"
				"%d,%d,%d,%d,%d,%.3f,%.3f,%d,",
				gSnapshot.physicsDirectorPreset,
				gSnapshot.physicsAdaptiveLevel,
				gSnapshot.physicsBudgetMs,
				gSnapshot.physicsManagedFrameMs,
				gSnapshot.physicsManagedAverageMs,
				gSnapshot.physicsRailCollisionRunsPerSecond,
				gSnapshot.physicsRailCollisionSkipsPerSecond,
				gSnapshot.physicsProxyCollisionRunsPerSecond,
				gSnapshot.physicsProxyCollisionSkipsPerSecond,
				gSnapshot.physicsRailAiRunsPerSecond,
				gSnapshot.physicsRailAiSkipsPerSecond,
				gSnapshot.physicsProxyAiRunsPerSecond,
				gSnapshot.physicsProxyAiSkipsPerSecond,
				gSnapshot.physicsSafetyPromotionsPerSecond,
				gSnapshot.physicsImminentPromotionsPerSecond,
				gSnapshot.physicsContactPromotionsPerSecond,
				gSnapshot.physicsAdaptiveEscalationsPerSecond,
				gSnapshot.physicsAdaptiveRelaxationsPerSecond,
				gSnapshot.physicsManagedSimpleCollisionMs,
				gSnapshot.physicsManagedAiMs,
				gSnapshot.physicsRemoveAndAddSkippedPerSecond);
			fprintf(gLogFile, "%d,%d,%d,%d,%d,",
				gSnapshot.vehicleVisualBudgetMode,
				gSnapshot.vehicleVisualHighPerSecond,
				gSnapshot.vehicleVisualVloPerSecond,
				gSnapshot.vehicleVisualAtomicsSkippedPerSecond,
				gSnapshot.vehicleVisualOccupantsSkippedPerSecond);
			fprintf(gLogFile,
				"%d,%d,%.2f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,",
				gSnapshot.renderScaleRequestedPercent,
				gSnapshot.renderScaleSelectedPresetPercent,
				gSnapshot.renderScaleEffectivePercent,
				gSnapshot.renderScaleActualWidth,
				gSnapshot.renderScaleActualHeight,
				gSnapshot.renderScaleRecommendedWidth,
				gSnapshot.renderScaleRecommendedHeight,
				gSnapshot.renderScaleRuntimeMaxWidth,
				gSnapshot.renderScaleRuntimeMaxHeight,
				gSnapshot.renderScaleFallbackReason,
				gSnapshot.renderScalePreviousFallbackRequest,
				gSnapshot.renderScalePreviousFallbackPercent,
				gSnapshot.renderScalePreviousFallbackReason);
			fprintf(gLogFile, "%d,%d,%d,%d,%d\n",
				gSnapshot.sgsrMode,
				gSnapshot.sgsrSceneWidth,
				gSnapshot.sgsrSceneHeight,
				gSnapshot.sgsrOutputWidth,
				gSnapshot.sgsrOutputHeight);
			fflush(gLogFile);
		}
		gLogWindowStartedMs = now;
		gLogWindowFrames = 0;
		gWindowAppMaxMs = 0.0f;
		gWindowPreMaxMs = 0.0f;
		gWindowVkBeginMaxMs = 0.0f;
		gWindowStepMaxMs = 0.0f;
		gWindowPostMaxMs = 0.0f;
		gWindowVkEndMaxMs = 0.0f;
		memset(gWindowPhaseMaxMs, 0,
			sizeof(gWindowPhaseMaxMs));
		gWindowSimOtherMaxMs = 0.0f;
		gWindowRenderOtherMaxMs = 0.0f;
		gWorldSimMaxMs = 0.0f;
		memset(gEntitySimMaxMs, 0, sizeof(gEntitySimMaxMs));
		gWorldAnimationMaxMs = 0.0f;
		gWorldCollisionMaxMs = 0.0f;
		memset(gWorldEntityPhaseMaxMs, 0,
			sizeof(gWorldEntityPhaseMaxMs));
		memset(gRenderEntityMaxMs, 0, sizeof(gRenderEntityMaxMs));
		memset(gRenderFadingEntityMaxMs, 0,
			sizeof(gRenderFadingEntityMaxMs));
		memset(gVehicleRenderPhaseMaxMs, 0,
			sizeof(gVehicleRenderPhaseMaxMs));
	}
	gAppFrameOpen = false;
	gVkBeginOpen = false;
	gVkEndOpen = false;
	ResetOpenPhases();
	// Cache before BeginFrame clears LOD and backend counters; both UIs use it.
	if(gCaptureDisplayMode == 3 || gDesktopObserver) UpdateRenderingDetails();
}

void
QuestProfilerCountVisibleBuilding(const CEntity *entity)
{
	if(!gProfilerEnabled || !gAppFrameOpen || entity == nil)
		return;
	const uintptr_t value = reinterpret_cast<uintptr_t>(entity);
	uint32 slot = (uint32)((value >> 4) ^ (value >> 17)) &
		(ARRAY_SIZE(gFrameVisibleBuildingSlots)-1);
	for(uint32 probe = 0;
	    probe < ARRAY_SIZE(gFrameVisibleBuildingSlots); probe++){
		const CEntity *existing = gFrameVisibleBuildingSlots[slot];
		if(existing == entity)
			return;
		if(existing == nil){
			gFrameVisibleBuildingSlots[slot] = entity;
#if 0
			CBaseModelInfo *modelInfo =
				CModelInfo::GetModelInfo(entity->GetModelIndex());
			if(modelInfo != nil && modelInfo->IsBuilding() &&
			   ((CSimpleModelInfo*)modelInfo)->m_wetRoadReflection)
				gFrameVisibleRoads++;
			else
#endif
				gFrameVisibleBuildings++;
			return;
		}
		slot = (slot+1) & (ARRAY_SIZE(gFrameVisibleBuildingSlots)-1);
	}
}

QuestProfilerSnapshot
QuestProfilerGetSnapshot(void)
{
	return gSnapshot;
}

void QuestProfilerCountPlayerWeaponUse(void)
{
	if(gProfilerEnabled) ++gPlayerWeaponUses;
}

} // namespace androidgame
