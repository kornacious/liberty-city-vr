#pragma once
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
namespace profiler_detail {

extern bool gProfilerEnabled;
extern bool gDesktopObserver;
extern WorldOcclusion::Preview gOcclusionPreview;
extern char gRenderingDetails[4096];
extern bool gRecordingEnabled;
extern questperf::ProfilingState gProfilingState;
extern int gCaptureDisplayMode;
extern std::string gCaptureContext;
extern std::string gLastCaptureStem;
extern bool gAppFrameOpen;
extern bool gVkBeginOpen;
extern bool gStepOpen;
extern bool gVkEndOpen;
extern double gAppFrameStartedMs;
extern double gVkBeginStartedMs;
extern double gStepStartedMs;
extern double gStepEndedMs;
extern double gVkEndStartedMs;
extern double gLogWindowStartedMs;
extern int gLogWindowFrames;
extern float gLocalCpuAppMs;
extern float gWindowAppMaxMs;
extern float gWindowPreMaxMs;
extern float gWindowVkBeginMaxMs;
extern float gWindowStepMaxMs;
extern float gWindowPostMaxMs;
extern float gWindowVkEndMaxMs;
extern bool gPhaseOpen[QUEST_PROFILER_PHASE_COUNT];
extern double gPhaseStartedMs[QUEST_PROFILER_PHASE_COUNT];
extern float gFramePhaseMs[QUEST_PROFILER_PHASE_COUNT];
extern float gPhaseSmoothedMs[QUEST_PROFILER_PHASE_COUNT];
extern float gWindowPhaseMaxMs[QUEST_PROFILER_PHASE_COUNT];
extern float gSimOtherSmoothedMs;
extern float gWindowSimOtherMaxMs;
extern float gRenderOtherSmoothedMs;
extern float gWindowRenderOtherMaxMs;
extern float gWorldSimSmoothedMs;
extern float gWorldSimMaxMs;
extern float gEntitySimSmoothedMs[QUEST_WORLD_ENTITY_COUNT];
extern float gEntitySimMaxMs[QUEST_WORLD_ENTITY_COUNT];
extern float gWorldAnimationSmoothedMs;
extern float gWorldAnimationMaxMs;
extern float gWorldCollisionSmoothedMs;
extern float gWorldCollisionMaxMs;
extern float gWorldEntityPhaseSmoothedMs[QUEST_WORLD_ENTITY_COUNT] [QUEST_WORLD_SIM_PHASE_COUNT];
extern float gWorldEntityPhaseMaxMs[QUEST_WORLD_ENTITY_COUNT] [QUEST_WORLD_SIM_PHASE_COUNT];
extern float gFrameWorldSimMs;
extern uint64 gFrameRenderEntityNs[QUEST_RENDER_ENTITY_COUNT];
extern uint64 gFrameRenderFadingEntityNs[QUEST_RENDER_ENTITY_COUNT];
extern uint32 gFrameRenderEntityCalls[QUEST_RENDER_ENTITY_COUNT];
extern uint32 gFrameRenderFadingEntityCalls[QUEST_RENDER_ENTITY_COUNT];
extern uint64 gFrameVehicleRenderPhaseNs[QUEST_VEHICLE_RENDER_PHASE_COUNT];
extern uint32 gFrameVehicleOccupantsSubmitted;
extern uint32 gFrameVisibleBuildings;
extern uint32 gFrameVisibleRoads;
extern const CEntity *gFrameVisibleBuildingSlots[4096];
extern float gRenderEntitySmoothedMs[QUEST_RENDER_ENTITY_COUNT];
extern float gRenderEntityMaxMs[QUEST_RENDER_ENTITY_COUNT];
extern float gRenderFadingEntitySmoothedMs[QUEST_RENDER_ENTITY_COUNT];
extern float gRenderFadingEntityMaxMs[QUEST_RENDER_ENTITY_COUNT];
extern float gVehicleRenderPhaseSmoothedMs[QUEST_VEHICLE_RENDER_PHASE_COUNT];
extern float gVehicleRenderPhaseMaxMs[QUEST_VEHICLE_RENDER_PHASE_COUNT];
extern char gLogPath[512];
extern FILE *gLogFile;
extern char gCaptureDirectory[512];
extern questperf::Writer gCaptureWriter;
extern questperf::Frame gCaptureFrame;
extern questperf::PlayerEvents gCaptureEvents;
extern questperf::VehicleSpeedPeak gVehicleSpeedPeak;
extern uint64 gCaptureId, gPreviousCaptureStartNs;
extern uint32 gPlayerWeaponUses;
extern QuestProfilerSnapshot gSnapshot;
extern int32 gPreviousSpawnTrace[16];
extern int32 gPreviousSpawnAttempts;
extern int32 gPreviousSpawnSuccess;
extern int32 gPreviousTrafficJobHits;
extern int32 gPreviousTrafficJobMisses;
extern int32 gPreviousTrafficJobDispatches;
extern int32 gPreviousTrafficJobSkips;
extern int32 gPreviousTrafficCruiseEligible;
extern int32 gPreviousTrafficCruiseHits;
extern int32 gPreviousTrafficCruiseMisses;
extern int32 gPreviousTrafficCruiseStale;
extern int32 gPreviousCollisionFlatScopes;
extern int32 gPreviousCollisionFlatBuilds;
extern int32 gPreviousCollisionFlatReuses;
extern int32 gPreviousCollisionFlatStale;
extern int32 gPreviousCollisionFlatOverflows;
extern int32 gPreviousCollisionFlatItems;
extern int32 gPreviousCollisionFlatSavedNodeVisits;
extern QuestPhysicsDirectorSnapshot gPreviousPhysicsDirector;
extern QuestVehicleVisualBudgetSnapshot gPreviousVehicleVisualBudget;


int32 CounterDelta(uint64 current, uint64 previous);
double NowMilliseconds(void);
uint64 NowNanoseconds(void);
float Smooth(float previous, float sample);
void Record(float sample, float *smoothed, float *windowMaximum);
void ResetOpenPhases(void);
void CloseOpenPhases(double now);
questperf::Player CapturePlayer(void);
void StartFrameCapture(void);
void UpdatePhaseSnapshot(void);
void UpdatePhaseMaximumSnapshot(void);
void SampleDiagnostics(void);
void UpdateRenderingDetails(void);
void UpdateProfilerRecording(bool enabled);

} // namespace profiler_detail
} // namespace androidgame
