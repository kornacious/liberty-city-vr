"""Compile production cutscene camera discovery/selection with synthetic actors."""
from pathlib import Path
import os, shutil, subprocess, tempfile

ROOT = Path(__file__).resolve().parents[3]
cutscene_source = (ROOT / 'overlay/src/skel/android/VrCutsceneCamera.cpp').read_text()
helpers_start = cutscene_source.index('RpHAnimHierarchy*\nGetPosedHeadHierarchy(')
helpers_end = cutscene_source.index('struct CutsceneCameraAnchorProfile {', helpers_start)
api_start = cutscene_source.index('namespace VrCutsceneCamera {', helpers_end)
api_end = cutscene_source.index('void\nGetCutsceneCameraAnchorOffset(', api_start)
count_start = cutscene_source.index('int\nandroidgame::VrCutsceneCameraCount(void)', api_end)
count_end = cutscene_source.index('bool\nandroidgame::VrCutsceneCameraAnchorCalibrationActive(', count_start)
production = (
    'namespace VrCutsceneCamera {\n'
    'bool GetAnimatedPedHeadPose(CEntity *actor, CVector *head, CVector *forward);\n'
    'bool GetCutsceneActorHead(int camera, CVector *head, CVector *forward);\n'
    '}\n'
    + cutscene_source[helpers_start:helpers_end]
    + cutscene_source[api_start:api_end] + '}\n'
    + cutscene_source[count_start:count_end]
    + 'using VrCutsceneCamera::GetAnimatedPedHeadPose;\n'
    + 'using VrCutsceneCamera::GetCutsceneActorHead;\n'
)
source = (ROOT / 'overlay/src/skel/android/android.cpp').read_text()
render_start = source.index('\t\tCVector forward = TheCamera.Cams[TheCamera.ActiveCam].Front;', source.index('}else if(cinematicCutscene){'))
render_end = source.index('\t\tif(usingSelectedActorHead){', render_start)
render = source[render_start:render_end]
fixture = r'''
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#define nil nullptr
#define NUMCUTSCENEOBJECTS 8
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(a[0]))
template<class T> T Min(T a,T b){return a<b?a:b;}
struct CVector { float x=0,y=0,z=0; CVector()=default; CVector(float a,float b,float c):x(a),y(b),z(c){} float MagnitudeSqr(){return x*x+y*y+z*z;} void Normalise(){float n=std::sqrt(MagnitudeSqr()); x/=n;y/=n;z/=n;} };
struct RwMatrix { CVector pos,up{0,1,0}; };
struct RwFrame { RwMatrix matrix; };
struct RpHAnimHierarchy { bool hasHead=true,hasMatrices=true; RwMatrix matrix; };
struct AnimBlendFrameData { RwFrame *frame=nullptr; };
struct RpClump { int type=1; bool skin=false,initialized=true; RpHAnimHierarchy *hier=nullptr; AnimBlendFrameData *head=nullptr; };
constexpr int rpCLUMP=1,BONE_head=2;
int RwObjectGetType(RpClump *c){return c->type;}
bool IsClumpSkinned(RpClump *c){return c->skin;}
RpHAnimHierarchy *GetAnimHierarchyFromSkinClump(RpClump *c){return c->hier;}
int RpHAnimIDGetIndex(RpHAnimHierarchy *h,int){return h->hasHead?0:-1;}
RwMatrix *RpHAnimHierarchyGetMatrixArray(RpHAnimHierarchy *h){return h->hasMatrices?&h->matrix:nullptr;}
bool RpAnimBlendClumpIsInitialized(RpClump *c){return c->initialized;}
AnimBlendFrameData *RpAnimBlendClumpFindFrame(RpClump *c,const char *name){assert(!std::strcmp(name,"Shead"));return c->head;}
RwMatrix *RwFrameGetLTM(RwFrame *f){return &f->matrix;}
CVector *RwMatrixGetPos(RwMatrix *m){return &m->pos;}
CVector *RwMatrixGetUp(RwMatrix *m){return &m->up;}
struct CVehicle;
struct CEntity { RpClump *m_rwObject=nullptr; CVector GetForward(){return {1,0,0};} };
struct CPlayerPed: CEntity { bool bInVehicle=false; CVehicle *m_pMyVehicle=nullptr; };
struct CVehicle { CEntity *pDriver=nullptr,*pPassengers[2]={}; };
using CPed=CEntity;
static CPlayerPed player;
CPlayerPed *FindPlayerPed(){return &player;}
struct CCutsceneMgr { static inline CEntity *objects[8]={}; static inline int count=0; static inline bool running=true,processing=false; static int GetNumCutsceneObjects(){return count;} static CEntity *GetCutsceneObject(int i){return objects[i];} static bool IsRunning(){return running;} static bool IsCutsceneProcessing(){return processing;} };
static CEntity *gCutsceneCameraActor=nullptr;
namespace androidgame { int VrCutsceneCameraCount(); static int camera=0; int VrCutsceneCamera(){return camera;} }
struct Camera { struct Cam {CVector Front{0,1,0};} Cams[1]; int ActiveCam=0; CVector GetPosition(){return {10,20,30};} } TheCamera;
'''
checks = r'''
static CEntity *renderCamera(bool trainCinematic=false){
RENDER
return usingSelectedActorHead ? gCutsceneCameraActor : nullptr;
}
int main(){
 RwFrame head; head.matrix.pos={1,2,3};
 AnimBlendFrameData frame{&head}; RpClump original; original.head=&frame;
 CEntity claude,other,prop; claude.m_rwObject=&original;
 RpHAnimHierarchy hierarchy; hierarchy.matrix.pos={4,5,6};
 RpClump skinned; skinned.skin=true; skinned.hier=&hierarchy; other.m_rwObject=&skinned;
 RpClump noHead; prop.m_rwObject=&noHead;
 player.m_rwObject=&original;
 CCutsceneMgr::objects[0]=&claude; CCutsceneMgr::objects[1]=&prop; CCutsceneMgr::objects[2]=&other; CCutsceneMgr::count=3;
 assert(androidgame::VrCutsceneCameraCount()==3);
 CVector position,direction;
 assert(GetCutsceneActorHead(1,&position,&direction)); assert(gCutsceneCameraActor==&claude); assert(position.x==1 && position.z==3);
 assert(GetCutsceneActorHead(2,&position,&direction)); assert(gCutsceneCameraActor==&other); assert(position.x==4);
 androidgame::camera=2; assert(renderCamera()==&other);
 androidgame::camera=1; assert(renderCamera()==&claude);
 androidgame::camera=0; assert(renderCamera()==nullptr); assert(gCutsceneCameraActor==nullptr);
 assert(!GetCutsceneActorHead(9,&position,&direction)); assert(!GetCutsceneActorHead(-1,&position,&direction));
 original.initialized=false; assert(androidgame::VrCutsceneCameraCount()==2); original.initialized=true;
 hierarchy.hasHead=false; assert(androidgame::VrCutsceneCameraCount()==2); hierarchy.hasHead=true;
 hierarchy.hasMatrices=false; assert(androidgame::VrCutsceneCameraCount()==2); hierarchy.hasMatrices=true;
 original.head=nullptr; assert(!HasAnimatedHead(&claude)); original.head=&frame;
 assert(!HasAnimatedHead(nullptr)); CEntity unloaded; assert(!HasAnimatedHead(&unloaded));
 head.matrix.up={0,0,1}; assert(GetAnimatedPedHeadPose(&claude,&position,&direction)); assert(direction.x==1 && direction.z==0);
 CCutsceneMgr::count=0; assert(androidgame::VrCutsceneCameraCount()==1); // Never use the parked player in formal scenes.
 CCutsceneMgr::running=false; CCutsceneMgr::processing=true; assert(androidgame::VrCutsceneCameraCount()==1);
 CCutsceneMgr::processing=false; assert(androidgame::VrCutsceneCameraCount()==2);
 CVehicle car; car.pDriver=&player; car.pPassengers[0]=&other; player.bInVehicle=true;player.m_pMyVehicle=&car;
 assert(androidgame::VrCutsceneCameraCount()==3); // Player is not duplicated as driver.
 puts("Cutscene cameras: original/skinned heads, selection, director, streaming and world actors passed.");
}
'''.replace('RENDER',render)
with tempfile.TemporaryDirectory(prefix='lcvr-cutscene-') as temp:
 temp=Path(temp); cpp=temp/'test.cpp'; cpp.write_text(fixture+production+checks)
 env=os.environ.copy()
 if os.name=='nt':
  compiler=os.environ.get('CXX')
  if not compiler:
   root=os.environ.get('LLVM_MINGW_ROOT')
   if root:
    candidate=Path(root)/'bin'/'x86_64-w64-mingw32-clang++.exe'
    if candidate.is_file(): compiler=str(candidate)
  if not compiler:
   compiler=shutil.which('x86_64-w64-mingw32-clang++') or shutil.which('clang++') or shutil.which('g++')
  if not compiler:
   for base in (Path('C:/LCVRBuild/.tools'), Path(__file__).resolve().parents[4]/'LCVRBuild/.tools'):
    if base.is_dir():
     matches=sorted(base.glob('llvm-mingw-*/bin/x86_64-w64-mingw32-clang++.exe'),reverse=True)
     if matches: compiler=str(matches[0]); break
  if not compiler:
   raise RuntimeError('Portable llvm-mingw x64 compiler not found; set LLVM_MINGW_ROOT or CXX.')
  exe=temp/'test.exe'
  if Path(compiler).name.lower() in ('cl', 'cl.exe', 'clang-cl', 'clang-cl.exe'):
   command=[compiler,'/nologo','/std:c++17','/EHsc','/utf-8',str(cpp),f'/Fe:{exe}']
  else:
   command=[compiler,'-std=c++17','-static-libgcc','-static-libstdc++',str(cpp),'-o',str(exe)]
 else:
  exe=temp/'test';command=[os.environ.get('CXX','c++'),'-std=c++17',str(cpp),'-o',str(exe)]
 subprocess.run(command,cwd=temp,env=env,check=True)
 subprocess.run([str(exe)],check=True)
