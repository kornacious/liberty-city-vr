// Profiler diagnostics sampling, perf CSV capture, and rendering-details formatting.
#include "QuestProfilerInternal.h"

namespace androidgame {
namespace profiler_detail {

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

} // namespace profiler_detail

using namespace profiler_detail;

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

namespace profiler_detail {
void UpdateRenderingDetails()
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
} // namespace profiler_detail

const char *QuestProfilerGetCaptureStem(){ return gLastCaptureStem.c_str(); }
void QuestProfilerSetCaptureContext(const char *context){
	gCaptureContext = context ? context : "";
	for(char &c : gCaptureContext) if(c == ',' || c == '\n' || c == '\r') c = '_';
}

namespace profiler_detail {
void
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


} // namespace profiler_detail

} // namespace androidgame
