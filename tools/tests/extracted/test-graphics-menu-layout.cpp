#define _CRT_SECURE_NO_WARNINGS
#include "../../../overlay/src/renderer/WorldLodPolicy.h"
#include "../../../librw/src/vulkan/DebugVisualization.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
using std::clamp;
using uint8=unsigned char;
#define nil nullptr
enum {VR_MENU_WIDTH=1024,VR_MENU_HEIGHT=768,QUEST_CPU_PERFORMANCE_COUNT=3,VR_OCCLUSION_CULLING_AUTHORED=2};
static int gVrOptimizationSelection,gWorldLodMode=WorldLodPolicy::On,gLodFadeTransitions=0;
static int gVrPerformanceSelection,gVrDiagnosticsSelection,gVrLightingSelection,gVrWaterSelection;
static int gFxaaIntegerStencil=0;
static int gVrVisualizationSelection;
static int gVrGraphicsSelection,gQuestRenderScalePercent=175,gQuestRefreshRateHz=90,gQuestMsaaSamples=4,gSpatialAaMode=1,gPs2AlphaTest=1,gGenerateMipmaps=1;
static int gFoliageSoftness=3,gRenderDiagnostics=1,gViceCityColorEnabled=1,gQuestCpuPerformanceMode=2,gQuestGpuPerformanceMode=2;
static int gDynamicLights=2,gDynamicLightIntensity=100,gDynamicLightGlowIntensity=100,gDynamicLightMax=16;
static int gCarReflections=1,gCarReflectionIntensity=100,gCarReflectionSsr=100,gCarReflectionSsrDistance=50,gCarReflectionScale=2;
static int gModernWater=1,gWaterWaves=100,gWaterSpeed=100,gWaterDistortion=100,gWaterReflection=100,gWaterSheen=100,gWaterGlint=100,gWaterSparks=100;
static int gSunShadows=1,gBuildingShadows=1,gWetRoadPuddles=1,gHdrBloom=1,gGtao=1,gRcasSharpening=40,gMaxAnisotropy=16;
static int gOcclusionCullingMode=2,gDistanceFog=1,gQuestQuickTestStart=1;
static int gFoveationLevel=0,gEyeTrackedFoveation=0,gSpaceWarp=0,gCompositorSharpening=0,gCurvedTheater=0,gVisibilityMask=0,gDepthLayerSubmit=0;
static int gLateLatch=0,gDynamicResolution=0,gPdaCompositorLayer=0;
static int gClassicFoliageCutout=0,gStaticSubmissionCache=0,gStaticMeshCull=0,gStaticArrayBatch=0,gCrossArrayBatch=0;
namespace xrvk {
enum {RENDER_SCALE_FALLBACK_NONE=0, FOVEATION_LEVEL_COUNT=5, COMPOSITOR_SHARPENING_COUNT=3};
struct RenderScaleStatus {float effectivePercent=100;unsigned actualWidth=2064,actualHeight=2272,recommendedWidth=2064,recommendedHeight=2272;int fallbackReason=0,previousFallbackReason=0,previousFallbackRequestedPercent=175,previousFallbackPercent=100;};
static bool valid=true;static RenderScaleStatus status;
static bool getRenderScaleStatus(RenderScaleStatus*out){*out=status;return valid;}
static int getPerformanceMode(){return gQuestCpuPerformanceMode;}
static int getActivePerformanceMode(){return 2;}
static int getActiveGpuPerformanceMode(){return 2;}
static const char*getRenderScaleFallbackReasonName(int){return "GAME RENDERER ALLOCATION";}
static bool isFoveationSupported(){return false;}
static bool isEyeTrackedFoveationSupported(){return false;}
static bool isSpaceWarpSupported(){return false;}
static bool isCompositorSharpeningSupported(){return false;}
static bool isCurvedTheaterSupported(){return false;}
static bool isVisibilityMaskSupported(){return false;}
static bool isPdaCompositorLayerSupported(){return false;}
static float getDynamicResolutionScale(){return 1.0f;}
}
template<typename T> static inline T Min(T a, T b){return a<b?a:b;}
template<typename T> static inline T Max(T a, T b){return a>b?a:b;}
enum {QUEST_CPU_PERFORMANCE_AUTO=0};
namespace VrCullViz {static bool active;static int calls;inline bool IsActive(){++calls;return active;}inline const char*StatusLine(){++calls;return "CULL SNAPSHOT: DRAWN 123 OUTSIDE 456 OCCLUDED 789";}}
namespace CMenuManager {static float m_PrefsLOD=1.2f;}
static constexpr int GS_PLAYING_GAME=1;
static int gGameState=GS_PLAYING_GAME;
static struct {bool m_bGameNotLoaded=false,m_bMenuActive=false;} FrontEndMenuManager;
namespace CRenderer {static const char*GetVrOcclusionCullingModeName(){return "AGGRESSIVE EXPERIMENTAL";}}
static bool QuestProfilerIsRecording(){return false;}
namespace CShadows {static bool IsRenderEnabled(){return true;}}
static int gProfilerDisplayMode=1,gOpaqueWorldAlphaFastPath=1,gOpaqueOrderExperiment=0,gMaskedAlphaPassSkip=0,gOpaqueMeshBatch=0,gStaticInstances=0,gWorldBackface=0,gWorldOcclusion=0;
struct Rect {int left,top,right,bottom;};
struct Text {std::string text;Rect bounds;};
struct Row {std::string text;int y,scale;bool selected;};
static std::vector<Text> texts;static std::vector<Row> drawnRows;static std::vector<Rect> highlights;
static unsigned checks;
static void Check(bool value,const char*why){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
static bool Overlap(Rect a,Rect b){return a.left<b.right&&a.right>b.left&&a.top<b.bottom&&a.bottom>b.top;}
static void FillVrMenuRect(int l,int t,int r,int b,uint8,uint8,uint8,uint8){if(l==85&&r==VR_MENU_WIDTH-85)highlights.push_back({l,t,r,b});}
static void DrawVrMenuText(const char*text,int center,int y,int scale,uint8,uint8,uint8){int width=int(std::strlen(text))*6*scale;texts.push_back({text,{center-width/2,y,center+width/2,y+7*scale}});}
[[maybe_unused]] static void QuestMenuPageColour(uint8*r,uint8*g,uint8*b){*r=100;*g=225;*b=255;}
static void DrawFullVrMenuRow(const char*,int,int,bool,bool=true,bool=false,bool=false,bool=false);
#include "graphics-menu-layout-production.inc"
static void DrawFullVrMenuRow(const char*text,int y,int scale,bool selected,bool available,bool warning,bool positive,bool highlight){drawnRows.push_back({text,y,scale,selected});DrawFullVrMenuRowNative(text,y,scale,selected,available,warning,positive,highlight);}
static void Clear(){texts.clear();drawnRows.clear();highlights.clear();VrCullViz::calls=0;}
static void Verify(){
 Check(VR_GRAPHICS_ITEM_COUNT==18,"graphics root exposes clean display, quality and submenu layout");
 Check(drawnRows.size()==VR_GRAPHICS_ITEM_COUNT,"all graphics settings plus Back drawn exactly once");
 Check(drawnRows[VR_GRAPHICS_LIGHTING].text=="LIGHTING & EFFECTS  < OPEN >","Graphics links to lighting & effects submenu");
 Check(drawnRows[VR_GRAPHICS_PERFORMANCE].text=="PERFORMANCE & XR  < OPEN >","Graphics links to performance & XR submenu");
 Check(drawnRows[VR_GRAPHICS_OPTIMIZATIONS].text=="RENDERER OPTIMIZATIONS  < OPEN >","Graphics links to renderer optimizations submenu");
 Check(drawnRows[VR_GRAPHICS_DIAGNOSTICS].text=="DIAGNOSTICS & DEBUG  < OPEN >","Graphics links to diagnostics submenu");
 Check(drawnRows.back().text=="BACK TO SETTINGS","Back remains last independent menu item");
 Check(highlights.size()==1,"exactly selected controller row highlighted");
 for(size_t i=0;i<drawnRows.size();i++){
  Check(drawnRows[i].selected==(int(i)==gVrGraphicsSelection),"selection and drawn highlight use identical row index");
  Check(drawnRows[i].scale==2,"graphics rows use compact readable font");
  Rect extent={85,drawnRows[i].y-5,VR_MENU_WIDTH-85,drawnRows[i].y+drawnRows[i].scale*7+4};
  Check(extent.top>=160&&extent.bottom<674,"row and selection background fit below subtitle and before status footer");
  if(drawnRows[i].selected){
   // Only one selection background is drawn. Its padding may share the empty
   // gap with a hypothetical neighboring selection, but must not cover text.
   if(i)Check(drawnRows[i-1].y+drawnRows[i-1].scale*7<=extent.top,"selection clears preceding text");
   if(i+1<drawnRows.size())Check(extent.bottom<=drawnRows[i+1].y,"selection clears following text");
  }
  if(drawnRows[i].selected)Check(highlights[0].top==extent.top&&highlights[0].bottom==extent.bottom,"actual shared row painter matches row selection bounds");
 }
 for(size_t i=0;i<texts.size();i++){
  const Rect a=texts[i].bounds;
  Check(a.left>=0&&a.right<=VR_MENU_WIDTH&&a.top>=0&&a.bottom<=VR_MENU_HEIGHT,"all visible text remains inside menu surface");
  for(size_t j=i+1;j<texts.size();j++)Check(!Overlap(a,texts[j].bounds),"header, all rows and simultaneous status lines remain separate");
 }
 for(const Text&t:texts)if(t.bounds.top>=674)Check(!Overlap(highlights[0],t.bounds),"Back selection background cannot cover footer text");
}
static void VerifyOptimizations(){
 Check(drawnRows.size()==VR_OPT_ITEM_COUNT,"all renderer optimization rows drawn once");
 Check(drawnRows.back().text=="BACK TO GRAPHICS","submenu returns to Graphics");
 Check(drawnRows[VR_OPT_WORLD_LOD].text.find(gWorldLodMode==WorldLodPolicy::Off?"OFF - HIGH DETAIL":gWorldLodMode==WorldLodPolicy::Aggressive?"AGGRESSIVE - EARLY / HIDE":gWorldLodMode==WorldLodPolicy::Performance?"PERFORMANCE - 1X SWITCH":"ON - CURRENT 2.2X MIN")!=std::string::npos,"all four LOD states visible");
 Check(drawnRows[VR_OPT_STATIC_INSTANCES].text==std::string("STATIC INSTANCING  < ")+(gStaticInstances?"ON":"OFF")+" >","instancing state preserved in submenu");
 Check(drawnRows[VR_OPT_WORLD_BACKFACE].text==std::string("WORLD BACKFACE CULL  < ")+(gWorldBackface?"ON":"OFF")+" >","backface state visible");
 Check(drawnRows[VR_OPT_WORLD_OCCLUSION].text==std::string("GPU WORLD OCCLUSION  < ")+(gWorldOcclusion?"ON":"OFF")+" >","occlusion state visible");
 Check(drawnRows[VR_OPT_LOD_FADE].text==std::string("LOD FADE TRANSITION  < ")+(gLodFadeTransitions?"ON":"OFF")+" >","LOD fade state visible");
 Check(drawnRows[VR_OPT_FXAA_INTEGER].text==std::string("FXAA INTEGER SAMPLING  < ")+(gFxaaIntegerStencil?"ON":"OFF")+" >","FXAA sampling state visible");
 Check(highlights.size()==1,"one submenu selection");
 for(size_t i=0;i<drawnRows.size();++i){
  Check(drawnRows[i].selected==(int(i)==gVrOptimizationSelection),"selection matches optimization row");
  Check(drawnRows[i].y>=164 && drawnRows[i].y+18<668,"submenu rows fit before explanation");
 }
 for(size_t i=0;i<texts.size();++i){
  const Rect r=texts[i].bounds;
  Check(r.left>=0&&r.right<=VR_MENU_WIDTH&&r.top>=0&&r.bottom<=VR_MENU_HEIGHT,"submenu text fits");
  for(size_t j=i+1;j<texts.size();++j)Check(!Overlap(r,texts[j].bounds),"submenu labels and notes do not overlap");
 }
}
static void VerifyDiagnostics(){
#if LIBERTYVR_DEV_TOOLS
 Check(VR_DIAG_ITEM_COUNT==8,"opt-in developer build includes visualizer and quick-test rows");
#else
 Check(VR_DIAG_ITEM_COUNT==6&&VrCullViz::calls==0,"shipping diagnostics omits developer visualizer and quick-test rows");
 for(const auto&t:texts)Check(t.text.find("CULLING VISUALIZER")==std::string::npos&&t.text.find("CULL SNAPSHOT")==std::string::npos&&t.text.find("QUICK TEST START")==std::string::npos,"shipping text omits developer visualizer and quick-start controls");
#endif
 Check(drawnRows.size()==VR_DIAG_ITEM_COUNT-(IsSimulationReplayAvailable()?0:1),"only available diagnostics rows drawn once");
 Check(std::count_if(drawnRows.begin(),drawnRows.end(),[](const Row&r){return r.text=="SIMULATION REPLAY  < OPEN >";})==(IsSimulationReplayAvailable()?1:0),"Replay appears once during live gameplay and is absent in frontend");
 Check(drawnRows.back().text=="BACK TO GRAPHICS","diagnostics returns to Graphics");
 Check(highlights.size()==1,"one diagnostics selection");
 for(size_t i=0;i<drawnRows.size();++i){
  const int logicalRow=int(i)+(!IsSimulationReplayAvailable()&&int(i)>=VR_DIAG_SIMULATION?1:0);
  Check(drawnRows[i].selected==(logicalRow==gVrDiagnosticsSelection),"selection follows logical diagnostics item");
 }
 for(size_t i=0;i<texts.size();++i){
  const Rect r=texts[i].bounds;
  Check(r.left>=0&&r.right<=VR_MENU_WIDTH&&r.top>=0&&r.bottom<=VR_MENU_HEIGHT,"diagnostics text fits");
  for(size_t j=i+1;j<texts.size();++j)Check(!Overlap(r,texts[j].bounds),"diagnostics labels and notes do not overlap");
 }
}
static void VerifySimplePage(const char*expectedBack,int expectedCount,int selected){
 Check((int)drawnRows.size()==expectedCount,"every row rendered");
 Check(drawnRows.back().text==expectedBack,"Back row returns to expected parent");
 Check(highlights.size()==1,"single selection highlight");
 for(size_t i=0;i<drawnRows.size();++i)Check(drawnRows[i].selected==(int(i)==selected),"highlight matches selection");
 for(size_t i=0;i<texts.size();++i){
  const Rect r=texts[i].bounds;
  Check(r.left>=0&&r.right<=VR_MENU_WIDTH&&r.top>=0&&r.bottom<=VR_MENU_HEIGHT,"page text fits");
  for(size_t j=i+1;j<texts.size();++j)Check(!Overlap(r,texts[j].bounds),"page labels and notes do not overlap");
 }
}
int main(){
 for(int mesh=0;mesh<rw::vulkan::DebugVisualization::MeshCount;++mesh)
 for(int mode=0;mode<rw::vulkan::DebugVisualization::ShadingCount;++mode)
  for(int selection=0;selection<VR_VIZ_ITEM_COUNT;++selection){
   Clear();rw::vulkan::DebugVisualization::Get().mesh=mesh;rw::vulkan::DebugVisualization::Get().shading=mode;gVrVisualizationSelection=selection;
   DrawQuestVisualizationPage();
   VerifySimplePage("BACK TO DIAGNOSTICS",VR_VIZ_ITEM_COUNT,selection);
  }
 rw::vulkan::DebugVisualization::Reset();
 for(int scenario=0;scenario<4;scenario++)for(int selected=0;selected<VR_GRAPHICS_ITEM_COUNT;selected++){
  Clear();gVrGraphicsSelection=selected;xrvk::valid=scenario!=0;
  xrvk::status.fallbackReason=scenario==3?1:0;xrvk::status.previousFallbackReason=scenario>=2?1:0;
  DrawQuestGraphicsPage();Verify();
 }
 for(int selected=0;selected<VR_PERF_ITEM_COUNT;++selected){
  Clear();gVrPerformanceSelection=selected;
  DrawQuestPerformancePage();
  VerifySimplePage("BACK TO GRAPHICS",VR_PERF_ITEM_COUNT,selected);
 }
 for(int selected=0;selected<VR_LIGHTING_ITEM_COUNT;++selected){
  Clear();gVrLightingSelection=selected;
  DrawQuestLightingPage();
  VerifySimplePage("BACK TO GRAPHICS",VR_LIGHTING_ITEM_COUNT,selected);
 }
 for(int selected=0;selected<VR_WATER_ITEM_COUNT;++selected){
  Clear();gVrWaterSelection=selected;
  DrawQuestWaterPage();
  VerifySimplePage("BACK TO GRAPHICS",VR_WATER_ITEM_COUNT,selected);
  for(const auto&r:drawnRows)Check(r.text.find("SSR RESOLUTION")==std::string::npos,"Water page does not duplicate SSR Resolution from Lighting");
 }
 for(int mode=0;mode<WorldLodPolicy::Count;++mode)for(int state=0;state<2;++state)
  for(int selection=0;selection<VR_OPT_ITEM_COUNT;++selection){
   Clear();gWorldLodMode=mode;gLodFadeTransitions=state;gFxaaIntegerStencil=state;gStaticInstances=state;gWorldBackface=state;gWorldOcclusion=state;gVrOptimizationSelection=selection;
   DrawQuestOptimizationsPage();VerifyOptimizations();
  }
 for(int context=0;context<4;++context)for(int prof=0;prof<4;++prof)
  for(int selection=0;selection<VR_DIAG_ITEM_COUNT;++selection){
   FrontEndMenuManager.m_bGameNotLoaded=context==1;FrontEndMenuManager.m_bMenuActive=context==2;gGameState=context==3?0:GS_PLAYING_GAME;
   Check(IsSimulationReplayAvailable()==(context==0),"replay requires loaded live world outside frontend");
   if(context!=0&&selection==VR_DIAG_SIMULATION)continue;
   Clear();gProfilerDisplayMode=prof;VrCullViz::active=prof==2;gVrDiagnosticsSelection=selection;
   DrawQuestDiagnosticsPage();VerifyDiagnostics();
   const char *labels[]={"OFF","ON","MINIMAL","DETAILED"};
   Check(drawnRows[VR_DIAG_PROFILER].text.find(labels[gProfilerDisplayMode])!=std::string::npos,"all profiler modes labeled");
  }
 std::printf("Graphics layout: %u checks PASS; %d rows, %d rendered states, dev-tools %d; every selectable row and footer separate.\n",checks,VR_GRAPHICS_ITEM_COUNT,4*VR_GRAPHICS_ITEM_COUNT,LIBERTYVR_DEV_TOOLS);
}
