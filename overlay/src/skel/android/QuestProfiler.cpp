// Per-frame VR profiler phase timing and entity/render submission counters.
#include "QuestProfilerInternal.h"

namespace androidgame {
namespace profiler_detail {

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


} // namespace profiler_detail

using namespace profiler_detail;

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
