#define _CRT_SECURE_NO_WARNINGS
#include "ragdoll-test-vector.h"
#include "../../../overlay/src/vehicles/SimulationReplayCore.h"
#include "../../../overlay/src/xr/BenchmarkIdentity.h"
#include "../../../overlay/src/xr/SourceIdentity.h"
#include "../../../overlay/src/core/QuestNativeSettings.h"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <sys/stat.h>
#define __ANDROID__
#include "../../../overlay/src/vehicles/SimulationReplay.h"
#include "../../../overlay/src/skel/android/QuestRenderDoc.h"
#include <cerrno>
static unsigned long long fakeNs=1000000000ULL;
#define CLOCK_MONOTONIC 0
static int clock_gettime(int,timespec *t){t->tv_sec=static_cast<time_t>(fakeNs/1000000000ULL);t->tv_nsec=long(fakeNs%1000000000ULL);return 0;}
static tm *gmtime_r(const time_t *t,tm *out){return gmtime_s(out,t)==0?out:nullptr;}
static std::string captureRoot;
namespace platform { static const char *gameDataRoot(){return captureRoot.c_str();} }
struct CClock {inline static unsigned char ms_nGameClockHours=8,ms_nGameClockMinutes=15;inline static unsigned short ms_nGameClockSeconds=30;};
struct CWeather {inline static short OldWeatherType=1,NewWeatherType=2,ForcedWeatherType=-1;inline static float InterpolationValue=.5f;};
#define LCVR_SIMULATION_REPLAY_ROOT captureRoot.c_str()
#define LCVR_RENDERDOC_CAPTURE_ROOT captureRoot.c_str()
static int mkdir(const char *path,int){std::error_code ec;std::filesystem::create_directories(path,ec);return ec? -1:0;}
static int lstat(const char *p,struct stat *s){return stat(p,s);}
#define S_ISREG(mode) (((mode)&S_IFMT)==S_IFREG)
struct dirent {char d_name[256]={};};
struct DIR {std::vector<std::string> files;size_t index=0;dirent entry;};
static DIR *opendir(const char *path){
    if(!std::filesystem::is_directory(path)) return nullptr;
    DIR *d=new DIR;for(const auto &e:std::filesystem::directory_iterator(path)) d->files.push_back(e.path().filename().string());return d;
}
static dirent *readdir(DIR *d){if(d->index>=d->files.size())return nullptr;std::snprintf(d->entry.d_name,sizeof(d->entry.d_name),"%s",d->files[d->index++].c_str());return &d->entry;}
static int closedir(DIR *d){delete d;return 0;}
using uint8=unsigned char;
enum {STATUS_PLAYER,STATUS_ABANDONED};
struct tHandlingData {
    float fTractionMultiplier=1,fTractionLoss=.8f,fBrakeDeceleration=.01f,fBrakeBias=.5f,fSuspensionForceLevel=1.5f,fSuspensionDampingLevel=.15f,fSuspensionBias=.5f,fSteeringLock=30;
    float fTractionBias=.5f,fSuspensionUpperLimit=.2f,fSuspensionLowerLimit=-.2f,fBuoyancy=1,fCollisionDamageMultiplier=1;
    int bABS=0;unsigned Flags=0;
    struct {
        float fEngineAcceleration=.02f,fMaxVelocity=1.0f,fMaxCruiseVelocity=1,fMaxReverseVelocity=-.2f;
        int nNumberOfGears=5,nDriveType='R',nEngineType='P',Flags=0;
        struct {float fMaxVelocity=1,fShiftUpVelocity=.9f,fShiftDownVelocity=.5f;} Gears[6];
    } Transmission;
};
struct CMatrix {void UpdateRW(){}};
class CEntity {public: virtual ~CEntity()=default;int kind=0,model=0;int GetModelIndex(){return model;}bool IsPed(){return kind==1;}bool IsVehicle(){return kind==2;}bool IsObject(){return kind==3;}bool IsDummy(){return kind==4;}};
class CVehicle:public CEntity {public:CVehicle(){kind=2;model=100;}int status=STATUS_PLAYER;bool IsCar(){return true;}int GetStatus(){return status;}};
class CPed:public CEntity {public:CPed(){kind=1;}CVehicle *m_pMyVehicle=nullptr;};
class CAutomobile:public CVehicle {
public:
    tHandlingData handling;tHandlingData *pHandling=&handling;CMatrix matrix;CVector pos,right=CVector(1,0,0),forward=CVector(0,1,0),up=CVector(0,0,1);
    CVector m_vecMoveSpeed,m_vecTurnSpeed,m_vecMoveFriction,m_vecTurnFriction,m_vecMoveSpeedAvg,m_vecTurnSpeedAvg,m_vecCentreOfMass;
    float m_fMass=1200,m_fTurnMass=2500,m_fGasPedal=0,m_fBrakePedal=0,m_fSteerAngle=0,m_fHealth=1000,m_fChangeGearTime=0,m_fFireBlowUpTimer=0,m_fDamageImpulse=0;
    float m_aSuspensionSpringRatioPrev[4]={},m_aWheelSpeed[4]={};CAutomobile *m_aGroundPhysical[4]={};CVector m_aGroundOffset[4];
    bool bIsHandbrakeOn=false,bIsStuck=false,bHasContacted=false,bHasHitWall=false;unsigned char m_nStaticFrames=0,m_nCurrentGear=1;unsigned repairs=0;
    const CVector &GetPosition(){return pos;}void SetPosition(CVector p){pos=p;}CVector &GetRight(){return right;}CVector &GetForward(){return forward;}CVector &GetUp(){return up;}
    CMatrix &GetMatrix(){return matrix;}void UpdateRwFrame(){}void Teleport(CVector p){pos=p;}void Fix(){++repairs;}void ExtinguishCarFire(){}void ResetSuspension(){}void RemoveAndAdd(){}
};
static CAutomobile car;static CVehicle *selectedCar=&car;static int poolHandle=5;static CPed player;
static CVehicle *FindPlayerVehicle(){return selectedCar;}
static CPed *FindPlayerPed(){return &player;}
static bool spawnAvailable=true;
static unsigned spawnCalls=0;
static bool SpawnVrVehicleForReplay(int model){
    ++spawnCalls;if(!spawnAvailable)return false;
    car.model=model;car.status=STATUS_PLAYER;selectedCar=&car;player.m_pMyVehicle=&car;
    ++poolHandle;return true;
}
struct CPools {static CVehicle *GetVehicle(int ref){return ref==poolHandle?&car:nullptr;}static int GetVehicleRef(CVehicle *){return poolHandle;}};
struct CWorld {static bool bProcessCutsceneOnly;static void Remove(CVehicle *){}static void Add(CVehicle *){}};
bool CWorld::bProcessCutsceneOnly;
struct CReplay {static bool playing;static bool IsPlayingBack(){return playing;}};bool CReplay::playing;
struct CTimer {static float step;static float GetTimeStepInSeconds(){return step;}static bool GetIsPaused(){return step==0;}static void Stop(){}static void Update(){}};float CTimer::step=.01f;
struct CGame {static int currLevel;};int CGame::currLevel=0;
struct CTheZones {static int GetLevelFromPosition(const CVector *){return 2;}};
struct CCollision {static int loads;static void SortOutCollisionAfterLoad(){++loads;}};int CCollision::loads=0;
struct CStreaming {static int loads;static CVector loaded;static void LoadScene(const CVector &p){++loads;loaded=p;}};int CStreaming::loads=0;CVector CStreaming::loaded;
static bool IsStreetLight(int id){return id==2001;}
static bool IsTreeModel(int id){return id==2002;}
static bool IsFence(int id){return id==2003;}
struct CCarCtrl {static bool ThisRoadObjectCouldMove(int id){return id==2004 || id==2005;}};
namespace ModelSets {enum eModelCategory {World,Vegetation,Vehicles,Peds,Weapons};static int asset=0;static std::string contentRootOverride;static int GetActiveForCategory(eModelCategory){return asset;}static const char *ContentRoot(){return contentRootOverride.empty()?captureRoot.c_str():contentRootOverride.c_str();}}
namespace androidgame {
static int profilerMode=0;static unsigned profileStarts=0,profileStops=0;static std::string profileContext;
static bool captureAvailable=true, activeProfiling=false, captureRecording=false;
static int replayProfiling=0;static std::string captureStem;
static void UpdateRecording(){bool next=replayProfiling?replayProfiling==2:activeProfiling;if(next&&!captureRecording){++profileStarts;captureStem="test-profile-"+std::to_string(profileStarts);}if(!next&&captureRecording)++profileStops;captureRecording=next;}
static void QuestProfilerSetReplayProfiling(int state){replayProfiling=state;UpdateRecording();}
static bool QuestProfilerIsRecording(){return captureRecording;}
static void QuestProfilerSetDisplayMode(int m){profilerMode=m;}
static void QuestProfilerSetCaptureContext(const char *s){profileContext=s;}
static const char *QuestProfilerGetCaptureStem(){return captureAvailable?captureStem.c_str():"";}
static bool rdocAvailable=false,rdocActive=false,rdocBusy=false;
static unsigned rdocStarts=0,rdocEnds=0;
bool QuestRenderDocAvailable(){return rdocAvailable;}
questcapture::RenderDocFrame::Result QuestRenderDocBegin(void*,const char*){
    if(!rdocAvailable)return questcapture::RenderDocFrame::Unavailable;
    if(rdocBusy)return questcapture::RenderDocFrame::Busy;
    ++rdocStarts;rdocActive=true;return questcapture::RenderDocFrame::Started;
}
questcapture::RenderDocFrame::Result QuestRenderDocEnd(bool keep){
    ++rdocEnds;rdocActive=false;return keep?questcapture::RenderDocFrame::Saved:questcapture::RenderDocFrame::Discarded;
}
bool QuestRenderDocActive(){return rdocActive;}
const char *QuestRenderDocCapturePath(){return "/local/test_frame.rdc";}
static int QuestProfilerGetDisplayMode(){return profilerMode;}
}
namespace rw { namespace vulkan {
static bool getFirstPersonNeutralPose(float p[3],float *yaw){p[0]=1;p[1]=2;p[2]=3;*yaw=.5f;return true;}
}}
#include "simulation-replay-runtime.inc"
static unsigned checks=0;
static void Check(bool ok,const char *why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
namespace androidgame {
enum {VR_MENU_WIDTH=1024,VR_MENU_HEIGHT=768};
enum {VR_DEBUG_WIDTH=512};
static uint8 gDebugPixels[512*64*4]={};
static bool gVrMenuVisible=false;
static QuestNativeSettings::Page *gNativeSettingsPage=nullptr;
static struct {bool m_bMenuActive=false,m_bGameNotLoaded=false;} FrontEndMenuManager;
#define nil nullptr
struct Rect {int left,top,right,bottom;};
static std::vector<Rect> textRects,highlightRects;
static int menuSelection=0;
static int *CurrentMenuSelection(){return &menuSelection;}
static void FillVrMenuRect(int l,int t,int r,int b,uint8,uint8,uint8,uint8){if(l==85)highlightRects.push_back({l,t,r,b});}
static void DrawVrMenuText(const char *s,int x,int y,int scale,uint8,uint8,uint8){const int w=int(std::strlen(s))*6*scale;textRects.push_back({x-w/2,y,x+w/2,y+7*scale});}
static void DrawDebugText(const char *s,int x,int y,int scale,uint8 r,uint8 g,uint8 b){DrawVrMenuText(s,x,y,scale,r,g,b);}
#include "simulation-replay-menu.inc"
#include "simulation-replay-hud.inc"
static bool Overlap(Rect a,Rect b){return a.left<b.right&&b.left<a.right&&a.top<b.bottom&&b.top<a.bottom;}
static void LayoutTests(){
    QuestNativeSettings::Page nativePage;
    Check(!nativePage.showStatusNotes,"status notes are opt-in for native pages");
    gNativeSettingsPage=&nativePage;DrawQuestSimulationPage();
    Check(nativePage.showStatusNotes && nativePage.rows.size()==SimulationReplayMenuRows,"replay native page includes its status notes and all rows");
    gNativeSettingsPage=nullptr;
    for(int scenario=0;scenario<4;++scenario){
    renderdocCapture=scenario!=0;rdocAvailable=scenario==1||scenario==3;captureResult=scenario==3?"saved":"off";
    for(int row=0;row<SimulationReplayMenuRows;++row){
        textRects.clear();highlightRects.clear();menuSelection=row;DrawQuestSimulationPage();
        Check(highlightRects.size()==1,"one selected replay row");
        for(size_t i=0;i<textRects.size();++i){
            const Rect a=textRects[i];Check(a.left>=0&&a.right<=1024&&a.top>=0&&a.bottom<=768,"replay menu text fits surface");
            for(size_t j=i+1;j<textRects.size();++j) Check(!Overlap(a,textRects[j]),"replay headings, rows and footers do not overlap");
            if(i<3 || i>=3+SimulationReplayMenuRows) Check(!Overlap(a,highlightRects[0]),"selected row does not cover heading or footer");
        }
    }
    }
    renderdocCapture=false;rdocAvailable=false;
}
}
static FILE *Temporary(){FILE *f=nullptr;tmpfile_s(&f);Check(f!=nullptr,"temporary file");return f;}
static SimulationReplayCore::Initial MakeInitial(){SimulationReplayCore::Initial s;s.vehicle.model=100;s.vehicle.pose[3]=s.vehicle.pose[7]=s.vehicle.pose[11]=1;return s;}
static SimulationReplayCore::Sample MakeSample(uint64_t us){SimulationReplayCore::Sample s;s.input.us=us;s.forward[1]=1;return s;}
static void CoreTests(){
    namespace C=SimulationReplayCore;
    auto initial=MakeInitial();auto s=MakeSample(0);s.input.gas=.5f;
    FILE *f=Temporary();Check(C::Header(f,initial)&&C::Write(f,s),"valid tape header and first sample");
    s.input.us=10000;s.input.gas=1;s.position[0]=10;s.speed=50;
    Check(C::Write(f,s),"second sample");std::fputs("END,20000\n",f);std::rewind(f);C::Tape t;
    Check(t.Load(f),"completed tape loads");std::fclose(f);
    C::Sample out;Check(t.At(5000,out)&&out.input.gas==.5f&&out.position[0]==5&&out.speed==25,"hold inputs while interpolating route at different replay frame rate");
    C::RouteState route;Check(!t.Route(out,route),"implausible path velocity rejected by assistance");
    Check(t.At(10000,out)&&out.input.gas==1,"input boundary");Check(!t.At(0,out)&&!t.At(20000,out),"backward time and exact end rejected");
    f=Temporary();C::Header(f,initial);std::rewind(f);char header[1024];Check(std::fgets(header,sizeof(header),f)!=nullptr,"V2 header fixture");std::fclose(f);
    std::string legacy=header;legacy.replace(0,11,"LCVR_SIM_V1");legacy.erase(legacy.rfind(','));legacy+='\n';
    f=Temporary();std::fputs(legacy.c_str(),f);C::Write(f,MakeSample(0));std::fputs("END,10000\n",f);std::rewind(f);C::Tape old;
    Check(old.Load(f)&&old.initial.recordingGhost==-1,"legacy V1 demos remain readable with unknown recording ghost state");std::fclose(f);
    auto portable=MakeInitial();portable.portableHandling=true;portable.handling[0]=1200;portable.handling[19]=5;portable.handling[24]=1024;
    auto compatible=portable;compatible.handling[0]=1200.001f;compatible.vehicle.signature=123;
    Check(C::HandlingMatches(portable,compatible),"numeric handling accepts bounded cross-platform rounding independently of legacy hash");
    compatible.handling[0]=1201;Check(!C::HandlingMatches(portable,compatible),"real mass changes rejected");
    compatible=portable;compatible.handling[24]=1025;Check(!C::HandlingMatches(portable,compatible),"handling flags must match exactly");
    portable.handling[24]=2147483648.;compatible=portable;compatible.handling[24]=2147483649.;
    Check(!C::HandlingMatches(portable,compatible),"high handling flag bits retain exact integer precision");
    f=Temporary();Check(C::Header(f,portable),"V3 header written");C::Write(f,MakeSample(0));std::fputs("END,10000\n",f);std::rewind(f);C::Tape portableTape;
    Check(portableTape.Load(f)&&portableTape.initial.portableHandling&&portableTape.initial.handling==portable.handling,"V3 numeric handling round trip");std::fclose(f);
    for(const char *row:{"0,nan,0,0,0,0,0,0,0,1,0,0\nEND,1\n","0,2,0,0,0,0,0,0,0,1,0,0\nEND,1\n","1,0,0,0,0,0,0,0,0,1,0,0\nEND,2\n","0,0,0,0,0,0,0,0,0,1,0,0\n0,0,0,0,0,0,0,0,0,1,0,0\nEND,2\n","0,0,0,0,0,0,0,0,0,1,0,0\n","0,0,0,0,0,0,0,0,0,1,0,0\nEND,120000001\n","0,0,0,0,0,0,0,0,0,1,0,0junk\nEND,1\n","0,0,0,0,0,0,0,0,0,1,0,0\nEND,1\ntrailing"}){
        f=Temporary();C::Header(f,initial);std::fputs(row,f);std::rewind(f);C::Tape bad;Check(!bad.Load(f),"malformed or unfinished tape rejected");std::fclose(f);
    }
    initial.gear=6;Check(!C::Valid(initial),"out-of-bounds transmission gear rejected");initial.gear=1;
    initial.vehicle.pose[3]=-1;Check(!C::Valid(initial),"reflected transform rejected");
    s=MakeSample(0);float p[]={3,4,0},forward[]={0,1,0};C::Drift drift;
    Check(drift.Add(s,p,forward,10)&&drift.Rms()==5&&drift.maxSpeed==10,"drift uses meters and kmh");p[0]=51;
    Check(!drift.Add(s,p,forward,0),"large drift abort threshold");
    p[0]=std::numeric_limits<float>::quiet_NaN();Check(!drift.Add(s,p,forward,0)&&drift.invalid,"nonfinite drift state is distinguished from ordinary divergence");
    C::Tape path;auto first=MakeSample(0),second=MakeSample(1000000);second.position[0]=-10;path.samples={first,second};path.endUs=2000000;
    Check(path.At(500000,out)&&path.Route(out,route)&&route.position[0]==-5&&std::fabs(route.move[0]+.2f)<.00001f,"route assistance derives signed world velocity from recorded positions");
    Check(std::fabs(route.right[0]-1)<.00001f&&std::fabs(route.up[2]-1)<.00001f,"route basis stays orthonormal");
    for(int a=0;a<2;++a)for(int b=0;b<2;++b)for(int da=0;da<2;++da)for(int db=0;db<2;++db){
        Check(C::IgnorePair(true,a!=0,b!=0,da!=0,db!=0)==C::IgnorePair(true,b!=0,a!=0,db!=0,da!=0),"ghost collision policy symmetric");
        Check(!C::IgnorePair(false,a!=0,b!=0,da!=0,db!=0),"ghost off always retains collision");
    }
}
static double testFrameIntervalMs=10;
static void Frame(bool after=true){androidgame::SimulationReplayBeginFrame();androidgame::SimulationReplayInputs(&car);androidgame::SimulationReplayInputs(&car);androidgame::SimulationReplayEndFrame();fakeNs+=static_cast<unsigned long long>(testFrameIntervalMs*1000000);androidgame::SimulationReplayObserveFrame(fakeNs,testFrameIntervalMs);if(after)androidgame::SimulationReplayAfterAppFrame();}
static void Stop(){androidgame::SimulationReplayMenuAction(3,1);androidgame::SimulationReplayAfterAppFrame();}
static void Prepare(){for(int i=0;i<220 && androidgame::mode!=androidgame::Playing;++i)Frame();Check(androidgame::mode==androidgame::Playing,"preparation transitions to live physics playback");}
static void RuntimeTests(){
    using namespace androidgame;
    captureRoot=(std::filesystem::current_path()/".cache"/("simulation-host-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))).string();
    Frame();Check(!std::filesystem::exists(captureRoot),"idle runtime does not write files");
    Check(forwardView && !SimulationReplayForwardViewRun(),"forward benchmark defaults on but idle retains live tracking");
    Check(!SimulationReplayMenuAction(2,1)&&std::strstr(SimulationReplayStatus(),"NO RECORDED"),"missing playback keeps menu open with a useful message");
    Check(!SimulationReplayConsumeStartFailure(),"synchronous menu failure does not request a reopen");
    selectedCar=nullptr;Check(!SimulationReplayMenuAction(0,1)&&std::strstr(SimulationReplayStatus(),"ENTER AN AUTOMOBILE"),"on-foot start stays in menu with explanation");selectedCar=&car;
    SimulationReplayMenuAction(0,1);fakeNs+=4000000000ULL;SimulationReplayAfterAppFrame();Check(SimulationReplayConsumeStartFailure()&&std::strstr(SimulationReplayStatus(),"RESUME"),"paused gameplay cannot silently strand a queued start");
    Check(SimulationReplayMenuAction(0,1),"record queued from overlay");car.m_fGasPedal=.5f;
    SimulationReplayBeginFrame();Check(!SimulationReplayForwardViewRun(),"recording retains live head tracking");char hud[128];Check(SimulationReplayRecordingText(hud,sizeof(hud))&&std::strcmp(hud,"0.0S RECORDED / 120.0S")==0,"recording HUD starts at zero with selected limit");
    CVehicle recordingTraffic;CPed recordingPed;CEntity scenery;
    Check(SimulationReplayIgnoreCollision(&car,&recordingTraffic)&&SimulationReplayIgnoreCollision(&recordingPed,&car)&&!SimulationReplayIgnoreCollision(&car,&scenery),"default ghost recording ignores traffic both ways and retains scenery");
    CEntity prop;prop.kind=3;
    Check(SimulationReplayIgnoreCollision(&car,&prop)&&SimulationReplayIgnoreCollision(&prop,&car)&&!SimulationReplayIgnoreCollision(&recordingTraffic,&prop),"recording ignores physical props both ways without altering ambient interactions");
    prop.kind=4;Check(SimulationReplayIgnoreCollision(&prop,&car),"dummy props are ghost obstacles too");
    prop.kind=0;for(int id:{2001,2002,2003}){prop.model=id;Check(SimulationReplayIgnoreCollision(&car,&prop),"static street lights, trees and fences are ignored");}
    prop.kind=3;for(int id:{2004,2005}){prop.model=id;Check(!SimulationReplayIgnoreCollision(&car,&prop),"moving road/bridge objects retain contact");}
    textRects.clear();Check(VrSimulationRecordingPixels()!=nullptr,"recording panel works with profiling off");
    Check(textRects.size()==2&&textRects[0].left>=0&&textRects[1].right<=512&&textRects[1].bottom<=64,"timer glyphs fit compact panel");
    for(int i=0;i<130;++i)Frame();Check(sampleCount==130,"one sample per simulation frame despite repeated input hook");
    Check(SimulationReplayRecordingText(hud,sizeof(hud))&&std::strstr(hud,"1.3S"),"recording HUD reports elapsed simulation time");
    CTimer::step=0;Frame();Check(sampleCount==130,"paused simulation does not record");CTimer::step=.01f;Stop();
    Check(mode==Idle&&!demos.empty(),"stopping records and discovers demo");
    Check(!SimulationReplayRecordingText(hud,sizeof(hud))&&!VrSimulationRecordingPixels(),"recording timer disappears at completion");
    FILE *f=std::fopen(Path(label+".sim.csv").c_str(),"r");SimulationReplayCore::Tape saved;
    Check(f&&saved.Load(f)&&saved.samples.size()==130&&saved.initial.recordingGhost==1,"saved V2 tape preserves recording ghost state");if(f)std::fclose(f);
    CVehicle ambient;CPed ped;CEntity building;player.m_pMyVehicle=&car;
    Check(!SimulationReplayIgnoreCollision(&car,&ambient),"ghost does not affect ordinary gameplay");
    SimulationReplayMenuAction(2,1);Frame();Check(mode==Preparing&&!captureRecording,"preparation excluded from automatic capture");
    Check(SimulationReplayIgnoreCollision(&car,&ambient)&&SimulationReplayIgnoreCollision(&ambient,&car)&&SimulationReplayIgnoreCollision(&ped,&car),"car and ped contacts ignored in both directions");
    prop.model=0;Check(SimulationReplayIgnoreCollision(&car,&prop)&&SimulationReplayIgnoreCollision(&prop,&car),"playback ghosts props symmetrically too");
    Check(!SimulationReplayIgnoreCollision(&car,&building)&&!SimulationReplayIgnoreCollision(&ambient,&ped),"terrain and ambient mutual collisions retained");
    Check(SimulationReplayIgnoreDamage(&car,&ped)&&SimulationReplayIgnoreDamage(&ped,&player)&&!SimulationReplayIgnoreDamage(&ped,&ambient),"damage isolated around protected replay group");
    Prepare();Check(captureRecording&&profilerMode==0&&profileStarts==1&&profileContext.find("ghost=1")!=std::string::npos,"playback starts capture without changing display");
    Check(SimulationReplayForwardViewRun() && profileContext.find("view=fixed_forward")!=std::string::npos,"playback snapshots default forward view into capture provenance");
    const auto viewRun=SimulationReplayForwardViewRun();float neutral[3],yaw=0;
    Check(SimulationReplayForwardViewNeutralPose(neutral,&yaw)&&neutral[1]==2&&yaw==.5f,"view uses backend cockpit neutral pose");
    SimulationReplayMenuAction(9,1);Check(SimulationReplayForwardViewRun()==viewRun&&forwardView,"view policy cannot change halfway through a replay");
    car.m_fGasPedal=0;Frame();Check(car.m_fGasPedal==.5f,"playback overrides live driving controls");
    while(mode==Playing)Frame(false);
    Check(mode==Finishing&&captureRecording,"final playback frame remains measured before app frame completion");
    Check(!SimulationReplayForwardViewRun(),"ending replay releases benchmark view request");
    SimulationReplayAfterAppFrame();Check(mode==Idle&&!captureRecording&&profilerMode==0&&profileStops==1,"after final app frame capture closes");
    Check(std::filesystem::exists(Path(runId+".run.csv")),"run report persisted");
    Check(!SimulationReplayProtected(&car)&&!SimulationReplayProtected(&player),"ghost fully clears after playback");
    // Playback from foot spawns once; every repeat restores even a moving/overturned car.
    SimulationReplayMenuAction(13,-1);Check(repeatCount==10,"count wraps down to ten");
    SimulationReplayMenuAction(13,1);Check(repeatCount==1,"count wraps up to one");
    for(int i=1;i<10;++i)SimulationReplayMenuAction(13,1);
    const unsigned batchStarts=profileStarts,batchStops=profileStops,spawns=spawnCalls;
    selectedCar=nullptr;
    Check(SimulationReplayMenuAction(2,1),"playback queues on foot");Frame();
    Check(mode==Preparing&&selectedCar==&car&&spawnCalls==spawns+1,"on-foot playback spawns and seats player");
    std::vector<std::string> reports,profiles;
    activeProfiling=true;UpdateRecording();
    for(unsigned pass=1;pass<=10;++pass){
        Check(mode==Preparing&&!captureRecording&&runIteration==pass,"each pass prepares without profiling");
        Check(car.pos.x==saved.initial.vehicle.pose[0]&&car.m_vecMoveSpeed.MagnitudeSqr()==0,"repeat resets recorded position and velocity");
        Prepare();reports.push_back(runId);profiles.push_back(profile);
        Check(profileContext.find("repeat_index="+std::to_string(pass))!=std::string::npos,"capture provenance identifies pass");
        SimulationReplayMenuAction(13,1);Check(repeatCount==10,"count locked during playback");
        while(mode==Playing)Frame(false);
        car.m_vecMoveSpeed=CVector(1,2,3);car.m_vecTurnSpeed=CVector(2,1,3);car.up=CVector(0,0,-1);car.pos.x=2000;
        SimulationReplayAfterAppFrame();
        Check(std::filesystem::exists(Path(reports.back()+".run.csv")),"completed pass report saved before next start");
        std::ifstream reportFile(Path(reports.back()+".run.csv"));
        const std::string reportText((std::istreambuf_iterator<char>(reportFile)),std::istreambuf_iterator<char>());
        Check(reportText.find("profile,"+profiles.back()+"\n")!=std::string::npos&&
            reportText.find("repeat_index,"+std::to_string(pass)+"\nrepeat_count,10\n")!=std::string::npos,
            "each saved report references its own capture and correct batch pass");
        if(pass<10){
            Check(request==2&&repeatPending&&!captureRecording,"between passes keeps user's profiler preference suspended");
            Frame();Check(car.up.z==1,"moving overturned finish resets upright before next run");
        }
    }
    Check(mode==Idle&&captureRecording&&spawnCalls==spawns+1,"batch restores profiler preference and reuses its car");
    Check(profileStarts==batchStarts+11&&profileStops==batchStops+10,"ten separate captures and preference restored only once");
    std::sort(reports.begin(),reports.end());Check(std::adjacent_find(reports.begin(),reports.end())==reports.end(),"each pass has unique report name");
    std::sort(profiles.begin(),profiles.end());Check(std::adjacent_find(profiles.begin(),profiles.end())==profiles.end(),"each pass has its own performance capture");
    activeProfiling=false;UpdateRecording();
    // Stop during the inter-run gap must cancel the queued repeat.
    SimulationReplayMenuAction(2,1);Frame();Prepare();while(mode==Playing)Frame();
    Check(repeatPending,"next pass queued");Stop();Frame();Check(mode==Idle&&!request&&!repeatPending,"stop cancels queued repeat");
    SimulationReplayMenuAction(2,1);Frame();Prepare();car.handling.fTractionLoss=.7f;Frame();
    Check(mode==Idle&&!request&&!captureRecording,"abort cancels remaining passes");car.handling.fTractionLoss=.8f;
    // A failed restart releases the replay override instead of stranding profiling.
    SimulationReplayMenuAction(2,1);Frame();Prepare();while(mode==Playing)Frame();
    activeProfiling=true;car.handling.fTractionLoss=.7f;Frame();
    Check(mode==Idle&&!request&&captureRecording&&SimulationReplayConsumeStartFailure(),"failed restart cancels batch and restores profiler preference");
    activeProfiling=false;UpdateRecording();car.handling.fTractionLoss=.8f;
    // A report write failure must also cancel the remaining passes.
    SimulationReplayMenuAction(2,1);Frame();Prepare();
    std::filesystem::create_directory(Path(runId+".run.csv"));while(mode==Playing)Frame();
    Check(mode==Idle&&!request&&!captureRecording&&std::strstr(SimulationReplayStatus(),"REPORT WRITE FAILED"),"report persistence failure stops batch");
    repeatCount=1;car.up=CVector(0,0,1);car.m_vecMoveSpeed=CVector(0,0,0);car.pos.x=0;
    SimulationReplayMenuAction(9,1);SimulationReplayMenuAction(2,1);Frame();Prepare();
    Check(!SimulationReplayForwardViewRun()&&profileContext.find("view=live_head_tracking")!=std::string::npos,"OFF retains live head tracking and labels capture");Stop();
    SimulationReplayMenuAction(9,1);
    SimulationReplayMenuAction(2,1);Frame();Prepare();QuestProfilerSetDisplayMode(0);Frame();
    Check(mode==Playing&&captureRecording,"display changes do not interrupt playback capture");Stop();
    activeProfiling=true;UpdateRecording();
    SimulationReplayMenuAction(2,1);Frame();Prepare();Stop();
    Check(captureRecording&&activeProfiling,"stopped playback restores prior ON preference");
    activeProfiling=false;UpdateRecording();
    SimulationReplayMenuAction(2,1);Frame();captureAvailable=false;
    for(int i=0;i<220 && mode!=Idle;++i)Frame();
    Check(mode==Idle&&result.find("COULD NOT START")!=std::string::npos,"capture creation failure aborts benchmark");captureAvailable=true;
    SimulationReplayMenuAction(8,1);SimulationReplayMenuAction(2,1);Frame();Prepare();car.pos.x=51;Frame();Check(mode==Idle&&result.find("DRIFT")!=std::string::npos,"input-only mode retains drift abort without corrections");car.pos.x=0;SimulationReplayMenuAction(8,1);
    SimulationReplayMenuAction(4,1);SimulationReplayMenuAction(2,1);Frame();
    Check(!SimulationReplayIgnoreCollision(&car,&ambient),"ghost toggle respected");Prepare();Check(captureRecording,"playback always enables profiling");Stop();
    car.model=101;spawnAvailable=false;SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Idle&&SimulationReplayConsumeStartFailure()&&std::strstr(SimulationReplayStatus(),"CAR MODEL"),"failed spawn produces useful visible failure");
    spawnAvailable=true;SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Preparing&&car.model==100&&selectedCar==&car,"wrong model is replaced with recorded car and occupied by player");Stop();
    ModelSets::asset=1;matchedWorkload=true;SimulationReplayMenuAction(2,1);Frame();Check(mode==Idle,"changed assets rejected under matched workload");
    matchedWorkload=false;SimulationReplayMenuAction(2,1);Frame();Check(mode==Preparing,"cross-variant playback allowed when matched workload is off");Stop();ModelSets::asset=0;
    car.handling.fTractionLoss=.7f;SimulationReplayMenuAction(2,1);Frame();Check(mode==Idle,"changed handling rejected");car.handling.fTractionLoss=.8f;
    car.pos.x=2000;SimulationReplayMenuAction(2,1);Frame();Check(mode==Preparing&&car.pos.x==0&&CStreaming::loads>0&&CCollision::loads>0&&CGame::currLevel==2,"distant playback loads target island and scene before teleporting");Stop();
    SimulationReplayMenuAction(2,1);Frame();++poolHandle;Frame();Check(mode==Idle,"pool generation change releases stale replay binding");
    SimulationReplayMenuAction(0,1);Frame();selectedCar=nullptr;Frame();Check(mode==Idle,"player exit stops recording");selectedCar=&car;
    SimulationReplayMenuAction(6,1);SimulationReplayMenuAction(0,1);Frame();Check(!SimulationReplayIgnoreCollision(&car,&recordingTraffic),"recording ghost can be disabled independently");
    const std::string activePath=Path(label+".sim.csv");SimulationReplayMenuAction(7,1);Check(std::filesystem::exists(activePath)&&mode==Recording,"deletion cannot disrupt active capture");Stop();
    SimulationReplayMenuAction(6,1);
    duration=120;CTimer::step=.2f;SimulationReplayMenuAction(0,1);for(int i=0;i<605;++i)Frame();
    f=std::fopen(Path(label+".sim.csv").c_str(),"r");SimulationReplayCore::Tape maximum;
    Check(f&&maximum.Load(f)&&maximum.endUs==SimulationReplayCore::MaxTimeUs,"maximum-duration recording remains valid after frame overshoot");if(f)std::fclose(f);
    const std::string maximumPath=Path(label+".sim.csv");const std::string reportPath=Path("keep.run.csv");f=std::fopen(reportPath.c_str(),"w");std::fputs("kept",f);std::fclose(f);
    SimulationReplayMenuAction(7,1);Check(std::filesystem::exists(maximumPath),"delete requires an explicit second press");
    SimulationReplayMenuAction(7,1);Check(!std::filesystem::exists(maximumPath)&&std::filesystem::exists(reportPath),"delete removes only selected tape and retains reports");
    std::printf("Runtime artifacts: %s\n",captureRoot.c_str());
}
static void LongRoute(){
    using namespace androidgame;
    namespace C=SimulationReplayCore;
    selectedCar=&car;car.m_vecMoveSpeed=CVector(0,0,0);car.m_vecTurnSpeed=CVector(0,0,0);
    auto start=Initial(&car);start.vehicle.pose[0]=100;start.vehicle.pose[1]=100;start.vehicle.pose[2]=20;
    const std::string name=Unique();FILE *f=std::fopen(Path(name+".sim.csv").c_str(),"wx");Check(f!=nullptr,"create 120-second route");C::Header(f,start);
    bool wrote=true;
    for(unsigned i=0;i<12000;++i){
        const float t=float(i)*.01f;auto s=MakeSample(uint64_t(i)*10000);
        s.position[0]=100+10*t;s.position[1]=100+20*std::sin(t*.25f);s.position[2]=20;
        s.forward[0]=10;s.forward[1]=5*std::cos(t*.25f);C::Normalize(s.forward);
        s.input.gas=.7f;s.input.steer=.2f*std::sin(t*.25f);s.speed=36;
        wrote=wrote&&C::Write(f,s);
    }
    Check(wrote,"write all route frames");
    std::fputs("END,120000000\n",f);std::fclose(f);Refresh();selectedDemo=int(std::find(demos.begin(),demos.end(),name)-demos.begin());
    ghost=routeAssistance=true;CTimer::step=.01f;SimulationReplayMenuAction(2,1);Frame();Prepare();
    const unsigned repairsAtStart=car.repairs;unsigned frames=0;
    while(mode==Playing && frames<30000){
        // Deliberately different step lengths, delayed acceleration/turning,
        // and large disturbances must not end assisted benchmark playback.
        const float steps[]={.007f,.013f,.020f,.008f};CTimer::step=steps[frames%4];
        car.pos.x+=frames%100==0?80.0f:.3f;car.forward=CVector(-1,0,0);car.m_vecMoveSpeed=CVector(0,0,0);
        Frame();++frames;
    }
    Check(mode==Idle&&result=="COMPLETE"&&elapsed>=120000000,"assisted playback completes the full 120 seconds under mixed frame times and large drift");
    Check(corrections>5000&&correctionMax>=79.0f&&drift.maxPosition>=79.0f,"correction counts and pre-correction divergence remain visible");
    Check(car.repairs==repairsAtStart&&!captureRecording,"assistance does not repeatedly repair the car and closes profiling normally");
    f=std::fopen(Path(runId+".run.csv").c_str(),"r");char report[4096]={};Check(f!=nullptr,"assisted report persisted");std::fread(report,1,sizeof(report)-1,f);std::fclose(f);
    Check(std::strstr(report,"tracking,route_assisted")&&std::strstr(report,"route_corrections,")&&std::strstr(report,"estimated_path_velocity"),"assisted captures cannot be mistaken for unmodified simulation replay");
}
static void PlaybackHudTests(){
    using namespace androidgame;
    char text[80];Check(!SimulationReplayPlaybackText(text,sizeof(text)),"idle has no playback timer");
    tape.reset(new Core::Tape);tape->endUs=120000000;mode=Playing;elapsed=37200000;duration=30;
    Check(SimulationReplayPlaybackText(text,sizeof(text))&&std::strcmp(text,"PLAYING 37.2S OUT OF 120.0S")==0,"playback timer uses simulation time and recorded duration, not selected recording limit");
    for(uint64_t at:{0ULL,37200000ULL,119900000ULL,120100000ULL}){
        elapsed=at;profilerMode=2;textRects.clear();
        Check(VrSimulationRecordingPixels()!=nullptr&&textRects.size()==1,"minimal playback adds exactly one timer line");
        const Rect r=textRects[0];Check(r.left>=0&&r.right<=512&&r.top>=0&&r.bottom<=64,"longest playback time fits compact strip");
    }
    Check(SimulationReplayPlaybackText(text,sizeof(text))&&std::strcmp(text,"PLAYING 120.0S OUT OF 120.0S")==0,"display clamps elapsed time to recorded end");
    elapsed=37200000;tape->endUs=51114948;
    Check(SimulationReplayPlaybackText(text,sizeof(text))&&std::strcmp(text,"PLAYING 37.2S OUT OF 51.1S")==0,"early-stopped recordings display actual total duration");
    for(int display:{0,1}){profilerMode=display;Check(!VrSimulationRecordingPixels(),"playback strip only accompanies minimal profiling");}
    profilerMode=2;gVrMenuVisible=true;Check(!VrSimulationRecordingPixels(),"full menu hides playback strip");gVrMenuVisible=false;
    for(Mode inactive:{Preparing,Finishing,Idle}){mode=inactive;Check(!SimulationReplayPlaybackText(text,sizeof(text))&&!VrSimulationRecordingPixels(),"timer hidden during warmup and after stop/completion");}
    mode=Playing;runRepeatCount=runIteration=10;elapsed=tape->endUs=120000000;
    textRects.clear();Check(VrSimulationRecordingPixels()!=nullptr,"batch HUD displayed");
    Check(textRects[0].left>=0&&textRects[0].right<=512,"ten-of-ten HUD fits compact strip");
    runRepeatCount=runIteration=1;mode=Idle;
    tape.reset();profilerMode=0;duration=120;elapsed=0;
}
static void RenderDocReplayTests(){
    using namespace androidgame;
    selectedCar=&car;car.m_vecMoveSpeed=CVector(0,0,0);car.m_vecTurnSpeed=CVector(0,0,0);
    Check(!renderdocCapture,"RenderDoc defaults OFF for normal benchmarks");
    captureAtUs=0;SimulationReplayMenuAction(11,-1);Check(captureAtUs==119500000,"capture time wraps downward");
    SimulationReplayMenuAction(11,1);Check(captureAtUs==0,"capture time wraps upward in half seconds");
    SimulationReplayMenuAction(10,1);SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Idle&&SimulationReplayConsumeStartFailure()&&std::strstr(status,"THROUGH RENDERDOC"),"unattached capture run fails visibly before teleporting");
    rdocAvailable=true;captureAtUs=120000000;SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Idle&&std::strstr(status,"BEFORE THE DEMO END"),"capture beyond tape end rejected");
    captureAtUs=500000;SimulationReplayMenuAction(2,1);Frame();
    SimulationReplayBeginCaptureFrame(&car);Check(rdocStarts==0,"no capture during warmup");Prepare();
    Check(profileContext.find("renderdoc=1")!=std::string::npos,"capture run marked diagnostic before target");
    while(elapsed<runCaptureAtUs)Frame();
    CTimer::step=0;SimulationReplayBeginCaptureFrame(&car);Check(rdocStarts==0,"paused playback does not trigger");CTimer::step=.01f;
    SimulationReplayBeginCaptureFrame(&car);Check(rdocStarts==1&&captureFrameActive&&capturedAtUs>=500000,"first eligible frame starts at target");
    SimulationReplayBeginCaptureFrame(&car);SimulationReplayMenuAction(11,1);
    Check(rdocStarts==1&&captureAtUs==500000,"one-shot capture and frozen run options");
    SimulationReplayEndCaptureFrame(true);Check(captureResult=="saved"&&captureFile=="/local/test_frame.rdc"&&!captureFrameActive,"successful full frame records output");
    SimulationReplayBeginCaptureFrame(&car);Check(rdocStarts==1,"later frames cannot retrigger");Stop();
    FILE *f=std::fopen(Path(runId+".run.csv").c_str(),"r");char report[4096]={};Check(f!=nullptr,"capture run report exists");std::fread(report,1,sizeof(report)-1,f);std::fclose(f);
    Check(std::strstr(report,"renderdoc_result,saved")&&std::strstr(report,"renderdoc_target_us,500000"),"capture result and requested time persisted");
    car.m_vecMoveSpeed=CVector(0,0,0);captureAtUs=0;SimulationReplayMenuAction(2,1);Frame();Prepare();SimulationReplayBeginCaptureFrame(&car);
    SimulationReplayMenuAction(3,1);SimulationReplayAfterAppFrame();
    Check(mode==Finishing&&captureFrameActive,"report cleanup waits for XR capture end");
    SimulationReplayEndCaptureFrame(true);Check(mode==Idle&&captureResult=="saved","stop during capture finalizes safely after XR end");
    car.m_vecMoveSpeed=CVector(0,0,0);SimulationReplayMenuAction(2,1);Frame();Prepare();rdocBusy=true;
    const auto oldEnds=rdocEnds;SimulationReplayBeginCaptureFrame(&car);SimulationReplayEndCaptureFrame(true);
    Check(captureResult=="busy"&&!captureFrameActive&&rdocEnds==oldEnds,"foreign capture is not ended or discarded");rdocBusy=false;Stop();
    car.m_vecMoveSpeed=CVector(0,0,0);SimulationReplayMenuAction(2,1);Frame();Prepare();SimulationReplayBeginCaptureFrame(&car);SimulationReplayEndCaptureFrame(false);
    Check(captureResult=="discarded"&&!captureFrameActive,"non-rendered/teardown frame discards owned capture");Stop();
    car.m_vecMoveSpeed=CVector(0,0,0);captureAtUs=37000000;SimulationReplayMenuAction(2,1);Frame();Stop();
    Check(captureResult=="not_reached","early stop reports target not reached");
    renderdocCapture=false;rdocAvailable=false;captureAtUs=37000000;
}
static void CaptureSettingsTests(){
    using namespace androidgame;
    selectedCar=&car;car.m_vecMoveSpeed=CVector(0,0,0);car.up=CVector(0,0,1);
    ghost=routeAssistance=forwardView=true;matchedWorkload=false;repeatCount=1;
    const std::string first="20990101T000000Z-701",second="20990101T000000Z-702";
    for(const auto &name:{first,second}){
        FILE *f=std::fopen(Path(name+".sim.csv").c_str(),"wx");Check(f!=nullptr,"new per-demo fixture");
        auto state=Initial(&car);Check(Core::Header(f,state)&&Core::Write(f,MakeSample(0))&&Core::Write(f,MakeSample(1000000)),"baseline tape writes");
        std::fputs("END,2000000\n",f);std::fclose(f);
    }
    Refresh();selectedDemo=int(std::find(demos.begin(),demos.end(),first)-demos.begin());LoadCaptureSettings(first);
    Check(!renderdocCapture&&captureAtUs==0&&!captureSettings.baseline,"new demo has auto OFF, time zero and no baseline");
    SimulationReplayMenuAction(10,1);SimulationReplayMenuAction(11,1);
    Check(!renderdocCapture&&captureAtUs==0,"auto capture and time edit locked until completed baseline");
    SimulationReplayMenuAction(2,1);Frame();Prepare();
    const auto expectedAt=previousMeasureUs;testFrameIntervalMs=50;Frame();testFrameIntervalMs=10;
    Check(runWorstIntervalMs==50&&runWorstAtUs==expectedAt,"slow frame uses exact previous simulation timestamp");
    CTimer::step=0;testFrameIntervalMs=500;Frame();CTimer::step=.01f;testFrameIntervalMs=10;Frame();
    Check(runWorstIntervalMs==50,"paused interval and first resumed interval excluded");
    while(mode==Playing)Frame();
    Check(captureSettings.baseline&&captureSettings.completed==1&&captureSettings.worstIntervalMs==50&&captureAtUs==expectedAt&&!renderdocCapture,"completion stores lowest FPS and defaults exact target while keeping auto OFF");
    std::ifstream report(Path(runId+".run.csv"));const std::string reportText((std::istreambuf_iterator<char>(report)),{});
    Check(reportText.find("lowest_fps,20\n")!=std::string::npos&&reportText.find("lowest_fps_at_us,"+std::to_string(expectedAt)+"\n")!=std::string::npos,"run report stores FPS minimum and precise time");
    SimulationReplayMenuAction(10,1);Check(renderdocCapture,"auto becomes available after first completed playback");
    SimulationReplayMenuAction(11,1);const auto edited=expectedAt+500000;
    Check(captureAtUs==edited&&captureSettings.customTime,"explicit target edit retains timestamp precision");
    SimulationReplayMenuAction(1,1);Check(settingsDemo==second&&!renderdocCapture&&captureAtUs==0,"next demo has independent defaults");
    SimulationReplayMenuAction(1,-1);Check(settingsDemo==first&&renderdocCapture&&captureAtUs==edited,"selection reloads saved per-demo auto and target");
    settingsDemo.clear();LoadCaptureSettings(first);
    Check(renderdocCapture&&captureAtUs==edited&&captureSettings.worstAtUs==expectedAt,"settings survive process-style reload");
    // Manual requests operate while idle or playing and never consume the auto trigger.
    rdocAvailable=true;const unsigned starts=rdocStarts;const bool attempted=captureAttempted;
    Check(SimulationReplayMenuAction(14,1)&&manualPending,"idle manual capture queues and closes menu");
    Check(!SimulationReplayMenuAction(14,1),"duplicate pending manual request rejected");
    SimulationReplayBeginCaptureFrame(&car);Check(captureFrameActive&&captureIsManual&&rdocStarts==starts+1,"manual begins at next full XR frame without playback");
    SimulationReplayEndCaptureFrame(true);Check(manualResult=="saved"&&captureAttempted==attempted&&captureAtUs==edited,"manual save leaves auto attempt and time untouched");
    SimulationReplayBeginCaptureFrame(&car);Check(rdocStarts==starts+1,"manual request is one-shot");
    captureAtUs=1000000;SaveCaptureSettings();SimulationReplayMenuAction(2,1);Frame();Prepare();
    Check(SimulationReplayMenuAction(14,1),"manual works during auto-enabled playback before target");
    SimulationReplayBeginCaptureFrame(&car);SimulationReplayEndCaptureFrame(true);
    Check(!captureAttempted&&runCaptureAtUs==1000000,"manual capture does not consume scheduled auto target");
    while(elapsed<runCaptureAtUs)Frame();SimulationReplayBeginCaptureFrame(&car);
    Check(captureFrameActive&&!captureIsManual&&captureAttempted,"scheduled auto capture still starts at its target");SimulationReplayEndCaptureFrame(true);Stop();
    renderdocCapture=false;SaveCaptureSettings();matchedWorkload=true;
    SimulationReplayMenuAction(2,1);Frame();Prepare();
    Check(SimulationReplayMenuAction(14,1)&&runDiagnostic&&MatchedProfile::dirty,"manual works with auto OFF and marks matched run diagnostic");
    SimulationReplayBeginCaptureFrame(&car);SimulationReplayEndCaptureFrame(false);
    Check(manualResult=="discarded","manual owns and discards a non-rendered frame");
    const auto completed=captureSettings.completed;while(mode==Playing)Frame();
    Check(captureSettings.completed==completed&&captureAtUs==1000000,"manual diagnostic run cannot replace clean FPS baseline or custom target");
    // A busy external capture remains externally owned; a failed request can retry.
    rdocBusy=true;const unsigned ends=rdocEnds;SimulationReplayMenuAction(14,1);SimulationReplayBeginCaptureFrame(&car);SimulationReplayEndCaptureFrame(true);
    Check(!captureFrameActive&&manualResult=="busy"&&rdocEnds==ends,"manual never ends an external capture");rdocBusy=false;
    rdocAvailable=false;Check(!SimulationReplayMenuAction(14,1)&&!manualPending,"unattached manual request reports failure without a stranded request");
    // A partial first playback never unlocks auto capture.
    SimulationReplayMenuAction(1,1);SimulationReplayMenuAction(2,1);Frame();Prepare();Stop();
    Check(!captureSettings.baseline&&!renderdocCapture&&captureAtUs==0,"aborted first playback leaves auto locked and target zero");
    // Malformed settings fail closed instead of enabling automatic capture.
    {std::ofstream f(Path(second+".capture.csv"));f<<"LCVR_SIM_CAPTURE_V1\nauto,1\nat_us,999999999\ncustom,1\ncompleted,1\nworst_interval_ms,nan\nworst_at_us,0\n";}
    settingsDemo.clear();LoadCaptureSettings(second);Check(!captureSettings.baseline&&!renderdocCapture&&captureAtUs==0,"malformed persisted settings restore safe defaults");
    matchedWorkload=false;testFrameIntervalMs=10;
}
static void ExternalTape(const char *path){
    FILE *f=std::fopen(path,"r");SimulationReplayCore::Tape input;
    Check(f&&input.Load(f),"external replay tape loads");if(f)std::fclose(f);
    unsigned frames=0;bool valid=true;
    for(uint64_t time=0;time<input.endUs;){
        SimulationReplayCore::Sample s;SimulationReplayCore::RouteState r;
        if(!input.At(time,s)||!input.Route(s,r)){valid=false;break;}
        const unsigned steps[]={5000,11000,17000,7000};time+=steps[frames%4];++frames;
    }
    Check(valid,"external tape supports route assistance over its entire duration at mixed frame rates");
    std::printf("External tape: %.3f seconds, %zu source samples, %u route frames validated.\n",double(input.endUs)/1000000,input.samples.size(),frames);
}
static void MatchedRuntimeTests(){
    using namespace androidgame;
    std::filesystem::create_directories(captureRoot+"/data");
    const auto fixture=captureRoot+"/data/workload.fixture";
    {std::ofstream file(fixture);file<<"first";}
    const auto before=BenchmarkIdentity::Assets(captureRoot);
    {std::ofstream file(fixture);file<<"second";}
    Check(before!=BenchmarkIdentity::Assets(captureRoot),"asset identity follows file contents");
    car.m_vecMoveSpeed=CVector(0,0,0);car.up=CVector(0,0,1);selectedCar=&car;
    ghost=routeAssistance=forwardView=matchedWorkload=true;renderdocCapture=false;
    CClock::ms_nGameClockHours=8;CWeather::ForcedWeatherType=-1;
    SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Preparing && MatchedProfile::benchmark,"matched run suppresses desktop mirror during preparation");
    Check(CClock::ms_nGameClockHours==12 && CWeather::ForcedWeatherType==0,"matched run establishes fixed noon sunny environment");
    CClock::ms_nGameClockHours=9;Frame();Check(CClock::ms_nGameClockHours==12,"environment held each simulation step");
    Stop();
    Check(mode==Idle && !MatchedProfile::benchmark && CClock::ms_nGameClockHours==8 && CWeather::ForcedWeatherType==-1,"stop restores environment and mirror");
    Check(!assetIdentity.empty() && !routeIdentity.empty(),"matched run fingerprints route and assets before profiling");
    const auto variantRoot=captureRoot+"/variants/pc";
    std::filesystem::create_directories(variantRoot+"/DATA");
    {std::ofstream file(variantRoot+"/DATA/WORKLOAD.FIXTURE");file<<"variant-pc";}
    ModelSets::contentRootOverride=variantRoot;
    SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Preparing && assetIdentity==BenchmarkIdentity::Assets(variantRoot),"matched run fingerprints active ModelSets::ContentRoot variant");
    Stop();
    ModelSets::contentRootOverride.clear();
    matchedWorkload=false;
}
static void LegacyUpgradeTests(){
    using namespace androidgame;
    car.m_vecMoveSpeed=CVector(0,0,0);car.up=CVector(0,0,1);selectedCar=&car;
    auto legacy=Initial(&car);legacy.portableHandling=false;
    const auto name=Unique()+"-9";
    FILE *file=std::fopen(Path(name+".sim.csv").c_str(),"wx");Check(file!=nullptr,"legacy upgrade fixture created");
    Check(Core::Header(file,legacy)&&Core::Write(file,MakeSample(0)),"legacy upgrade fixture written");std::fputs("END,2000000\n",file);std::fclose(file);
    Refresh();selectedDemo=int(std::find(demos.begin(),demos.end(),name)-demos.begin());
    ghost=routeAssistance=forwardView=true;renderdocCapture=matchedWorkload=false;
    SimulationReplayMenuAction(2,1);Frame();
    Check(mode==Preparing && initial.portableHandling && label!=name,"exact-matching original setup upgrades into a new portable route");
    file=std::fopen(Path(name+".sim.csv").c_str(),"r");Core::Tape original;Check(file&&original.Load(file)&&!original.initial.portableHandling,"legacy original remains untouched");if(file)std::fclose(file);
    file=std::fopen(Path(label+".sim.csv").c_str(),"r");Core::Tape upgraded;Check(file&&upgraded.Load(file)&&upgraded.initial.portableHandling,"portable copy loads completely");if(file)std::fclose(file);
    Check(upgraded.samples.size()==original.samples.size()&&upgraded.endUs==original.endUs,"upgrade retains route samples and duration");Stop();
}
int main(int argc,char **argv){Check(androidgame::matchedWorkload,"matched benchmark defaults on");androidgame::matchedWorkload=false;CoreTests();RuntimeTests();LongRoute();PlaybackHudTests();RenderDocReplayTests();LegacyUpgradeTests();MatchedRuntimeTests();CaptureSettingsTests();androidgame::LayoutTests();for(int i=1;i<argc;++i)ExternalTape(argv[i]);std::printf("PASS: %u simulation replay checks\n",checks);}
