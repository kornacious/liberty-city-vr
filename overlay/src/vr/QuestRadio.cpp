#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestRadio.h"
#include "QuestGameSettings.h"
#include "VehiclePlacement.h"
#include "ModelSets.h"
#include "RadioBoardLayout.h"
#include "QuestAudio.h"
#include "QuestAudioDsp.h"
#include "VrSettingsStore.h"
#include "RadioBoardUi.h"
#include "VrHapticProfiles.h"
#include "RadioTitleMarquee.h"
#include "QuestMusic.h"
#include "NetGameSession.h"
#include "android.h"
#include "platform_android.h"
#include "OculusVR.h"
#include "Vehicle.h"
#include "Automobile.h"
#include "Pools.h"
#include "VehicleModelInfo.h"
#include "ModelInfo.h"
#include "ModelIndices.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "MusicManager.h"
#include "sampman.h"
#include "Frontend.h"
#include "CutsceneMgr.h"
#include "Camera.h"
#include "Pad.h"
#include "GameRenderCommand.h"
#include "vulkan/rwvk.h"
#include <chrono>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>

extern bool gVrFirstPersonActive;
extern CVehicle *FindPlayerVehicle(void);
extern const char *GetVrVehicleModelName(int model);
extern int32 gNumRetunePresses;
extern int32 gRetuneCounter;
static_assert(MI_FIRST_VEHICLE == 90 && MI_KURUMA == 111 && MI_BANSHEE == 119 && MI_GHOST == 150,
              "RadioBoardUi vehicle IDs must match ModelIndices.h");
namespace QuestRadio {
namespace {
using RadioBoard::Placement;
const char *keys[]={"Xmm","Ymm","Zmm","PitchDeg","YawDeg","RollDeg","ScalePercent"};
const char *labels[]={"RIGHT","FORWARD","UP","PITCH","YAW","ROLL","SIZE"};
Placement global,model,bundledGlobal,bundledModel,draft;
bool loaded=false, visible=true, edit=false, modelTarget=false, interacting=false, xDown=false;
bool triggerDown[2]={true,true};
bool laserActive=false;
unsigned interactingHands=0, pointingHands=0, blockedHandsMask=0;
RadioBoard::Touch touch[2];
CVehicle *touchVehicle=nil;
int32 lastRadioVehicleHandle=-1;
int modelId=-1, hover=-1, placementSet=-1;
double xSince=0;
char notice[96]="TOUCH BUTTONS OR HOLD X + TRIGGER";
std::string personal,defaults;
double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::string Section(int id) { return id<0?"Global":"Vehicle."+std::to_string(id); }
Placement Read(const std::string &path,int id) {
    Placement p;
    if(GetPrivateProfileIntA("RadioBoard","Version",0,path.c_str())!=1) return p;
    std::string section=Section(id);
    p.owned=GetPrivateProfileIntA(section.c_str(),"Enabled",0,path.c_str())==1;
    for(int i=0;i<7;++i) p.v[i]=RadioBoard::ClampValue(i,GetPrivateProfileIntA(section.c_str(),keys[i],p.v[i],path.c_str()));
    return p;
}
bool Write(const std::string &path,int id,const Placement &p) {
    // Whole file atomic replacement is handled below for personal saves.
    bool ok=WritePrivateProfileStringA("RadioBoard","Version","1",path.c_str())!=0;
    std::string section=Section(id);
    for(int i=0;i<7;++i) { char value[24]; snprintf(value,sizeof(value),"%d",p.v[i]); ok=WritePrivateProfileStringA(section.c_str(),keys[i],value,path.c_str())!=0 && ok; }
    return WritePrivateProfileStringA(section.c_str(),"Enabled",p.owned?"1":"0",path.c_str())!=0 && ok;
}
CVehicle *Vehicle() {
    CVehicle *v=FindPlayerVehicle();
    return v && v->pDriver==FindPlayerPed() && (v->IsCar() || v->IsBoat()) && !v->IsRealHeli() && !v->IsRealPlane()?v:nil;
}
void Load() {
    VehiclePlacement::runtime(); // Service live packs even when the player is on foot.
    if(!loaded) {
        personal=std::string(platform::configurationRoot())+"/radio_board.ini";
        defaults=std::string(platform::storageRoot())+"/radio_board_defaults.ini";
        global=Read(personal,-1); bundledGlobal=Read(defaults,-1);
        visible=GetPrivateProfileIntA("RadioBoard","Visible",1,personal.c_str())!=0;
        loaded=true;
    }
    CVehicle *current=Vehicle();
    if(current!=touchVehicle) { for(auto &t:touch) t.Reset(); touchVehicle=current; }
    int id=current?current->GetModelIndex():-1;
    int set=ModelSets::GetVehiclePlacementSet(id);
    if(id!=modelId || set!=placementSet) {
        placementSet=set;
        if(edit) CloseEditor();
        modelId=id; model=Read(personal,id); bundledModel=id<0?Placement():Read(defaults,id);
    }
}
const char *packKeys[]={"RadioX","RadioY","RadioZ","RadioPitch","RadioYaw","RadioRoll","RadioSize"};
int PlacementSet() { return ModelSets::GetVehiclePlacementSet(modelId); }
Placement Resolved() {
    Placement p=RadioBoard::Resolve(model,global,bundledModel,bundledGlobal);
    if(modelId>=0) for(int i=0;i<7;++i) {
        float scale=i<3?.1f:i==5?-1.f:1.f;
        float value=VehiclePlacement::runtime().value(PlacementSet(),modelId,packKeys[i],p.v[i]*scale);
        p.v[i]=(int)roundf(value/scale);
    }
    return p;
}
Placement TargetPlacement() { return modelTarget ? Resolved() : (global.owned?global:bundledGlobal); }
void BeginEdit() { if(!edit) { draft=TargetPlacement(); edit=true; } }
void SavePlacement(bool own=true) {
    draft.owned=own;
    if(modelTarget && modelId<0) { snprintf(notice,sizeof(notice),"ENTER A VEHICLE FIRST"); return; }
    if(modelTarget) {
        auto &store=VehiclePlacement::runtime(); auto next=store.personal;
        auto &entry=next.entries[VehiclePlacement::section(PlacementSet(),modelId)];
        for(int i=0;i<7;++i) {
            if(own) entry[packKeys[i]]=draft.v[i]*(i<3?.1f:i==5?-1.f:1.f);
            else entry.erase(packKeys[i]);
        }
        std::string error;
        if(!next.save(VehiclePlacement::personalPath(),error)) { snprintf(notice,sizeof(notice),"SAVE FAILED"); return; }
        store.personal=next;
        if(own || PlacementSet()==VehiclePlacement::TriPackSet) {
            edit=false;
            snprintf(notice,sizeof(notice),"%s",own?"PLACEMENT SAVED":"MODEL PLACEMENT RESET");
            return;
        }
    }
    // Preserve other personal sections, then atomically replace target
    // (fixes Win32 rename() EEXIST failure when overwriting an existing radio_board.ini).
    std::string temp=personal+".tmp";
    FILE *in=fopen(personal.c_str(),"rb"),*out=fopen(temp.c_str(),"wb");
    if(!out) { if(in) fclose(in); snprintf(notice,sizeof(notice),"SAVE FAILED"); return; }
    bool copied=true;
    if(in) { char buf[4096]; size_t n; while((n=fread(buf,1,sizeof(buf),in))) if(fwrite(buf,1,n,out)!=n) copied=false; if(ferror(in)) copied=false; fclose(in); }
    if(fclose(out)!=0) copied=false;
    int id=modelTarget?modelId:-1;
    std::string finalContent;
    const bool written = copied && Write(temp,id,draft) && VrSettingsStore::ReadWholeTextFile(temp, finalContent);
    remove(temp.c_str());
    if(written && VrSettingsStore::AtomicWriteTextFile(personal, finalContent)) {
        if(modelTarget) model=draft; else global=draft;
        if(VrSettingsStore::Global().IsInitialized()){
            VrSettingsStore::BatchGuard batch(VrSettingsStore::Global());
            const std::string sec = "RadioBoard." + Section(id);
            for(int i = 0; i < 7; ++i)
                VrSettingsStore::Global().SetInt(sec, keys[i], draft.v[i]);
        }
        edit=false; snprintf(notice,sizeof(notice),"PLACEMENT SAVED");
    } else { snprintf(notice,sizeof(notice),"SAVE FAILED"); }
}
struct Plane { CVector origin,right,up,normal; float width; };
bool BuildPlane(Plane &p) {
    Load(); CVehicle *v=Vehicle();
    if(!v || !visible || !gVrFirstPersonActive || OculusVR::IsQuestVehicleThirdPerson() ||
       FindPlayerPed()->DyingOrDead() || CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || androidgame::VrCutsceneCameraActor()!=nil ||
       FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded || TheCamera.m_WideScreenOn) return false;
    auto info=(CVehicleModelInfo*)CModelInfo::GetModelInfo(v->GetModelIndex()); if(!info) return false;
    CVector seat=info->GetFrontSeatPosn();
    Placement place=edit?draft:Resolved();
    float values[]={place.v[0]*.1f,place.v[1]*.1f,place.v[2]*.1f,(float)place.v[3],(float)place.v[4],(float)-place.v[5],(float)place.v[6]};
    if(!edit) for(int i=0;i<7;i++)values[i]=VehiclePlacement::runtime().value(PlacementSet(),modelId,packKeys[i],values[i]);
    auto b=VehiclePlacement::radio(VehiclePlacement::Vec(seat.x,seat.y,seat.z),v->IsBoat(),
        VehiclePlacement::Vec(values[0],values[1],values[2]),VehiclePlacement::Vec(values[3],values[4],values[5]));
    p.origin=v->GetPosition()+Multiply3x3(v->GetMatrix(),CVector(b.position.x,b.position.y,b.position.z));
    p.right=Multiply3x3(v->GetMatrix(),CVector(b.right.x,b.right.y,b.right.z));
    p.up=Multiply3x3(v->GetMatrix(),CVector(b.up.x,b.up.y,b.up.z));
    p.normal=Multiply3x3(v->GetMatrix(),CVector(-b.forward.x,-b.forward.y,-b.forward.z));
    p.width=.40f*values[6]/100.f; return true;
}
void Station(int direction) {
    if(NetGameSession::IsActive() && NetGameSession::IsLocalPlayerPassenger()) return;
    CVehicle *v=Vehicle(); if(!v || MusicManager.UsesPoliceRadio(v)) return;
    QuestGameSettings::CycleRadioStation(direction);
}
void Activate(int button) {
    if(NetGameSession::IsActive() && NetGameSession::IsLocalPlayerPassenger() && button != 2 && button != 3) return;
    bool custom=MusicManager.GetNextTrack()==USERTRACK;
    if(button<2) Station(button==0?-1:1);
    else if(button<4) {
        QuestGameSettings::SetMusicVolume(FrontEndMenuManager.m_PrefsMusicVolume+(button==2?-8:8));
    } else if(button<7 && custom) {
        if(button==5) QuestMusic::TogglePause(); else QuestMusic::Skip(button==4?-1:1);
    } else if(button==7) QuestMusic::Rescan();
}
const char *StationName() {
    static const char *names[]={"HEAD RADIO","DOUBLE CLEF","K-JAH","RISE FM","LIPS 106","GAME FM","MSX FM","FLASHBACK","CHATTERBOX","CUSTOM SOUNDTRACKS","POLICE RADIO","RADIO OFF"};
    int station=MusicManager.GetRadioInCar(); return station>=0 && station<12?names[station]:"RADIO OFF";
}
uint8_t gPixels[RadioBoardUi::Width * RadioBoardUi::Height * 4];
RwRaster *gRaster = nil;
RwTexture *gTexture = nil;
uint64_t gLastHash = 0;
double gLastAnimUpload = 0.0;
bool gTextureDirty = true;
std::string gMarqueePrev;
double gMarqueeStart = 0.0;

uint64_t HashState(const RadioBoardUi::RenderState &s) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    auto mixStr = [&](const char *str) {
        if(!str) { mix(0xFFu); return; }
        for(const unsigned char *p = (const unsigned char*)str; *p; ++p) mix(*p);
        mix(0x100u);
    };
    mix((uint64_t)(int)s.style);
    mix((uint64_t)s.stationIndex);
    mix((uint64_t)s.volumePercent);
    mix((uint64_t)(s.hoverButton + 2));
    mix((uint64_t)((s.isCustomStation ? 1 : 0) | (s.isPaused ? 2 : 0) |
                   (s.isPoliceRadio ? 4 : 0) | (s.isRadioOff ? 8 : 0) |
                   (s.isPlacementPreview ? 16 : 0)));
    mixStr(s.stationName);
    mixStr(s.trackTitle);
    mixStr(s.libraryStatus);
    mixStr(s.notice);
    return h;
}

bool EnsureTexture() {
    if(gTexture != nil && gRaster != nil) return true;
    gRaster = RwRasterCreate(RadioBoardUi::Width, RadioBoardUi::Height, 32,
                             rwRASTERTYPETEXTURE | rwRASTERFORMAT8888 | rwRASTERFORMATMIPMAP);
    if(gRaster == nil) return false;
    rw::vulkan::setRasterForceAutoMipmaps(gRaster, 1);
    gTexture = RwTextureCreate(gRaster);
    if(gTexture == nil) {
        RwRasterDestroy(gRaster);
        gRaster = nil;
        return false;
    }
    RwTextureSetFilterMode(gTexture, rwFILTERLINEARMIPLINEAR);
    gTextureDirty = true;
    return true;
}

void UploadTextureIfNeeded(const RadioBoardUi::RenderState &state, double now) {
    const uint64_t hash = HashState(state);
    const bool hasVfdEq = (state.style == RadioBoardUi::DashboardStyle::LoveSonicVfd) &&
                          !state.isRadioOff && !(state.isCustomStation && state.isPaused);
    const std::string glyphs = RadioTitle::Glyphs(state.trackTitle ? state.trackTitle : "");
    const float logicalWidth = (float)(glyphs.size() * 9);
    const float marqueeSpan = (state.style == RadioBoardUi::DashboardStyle::MaibatsuOem)
        ? (346.0f - 20.0f)
        : (358.0f - 20.0f);
    const bool hasScrollingMarquee = !state.isRadioOff && (logicalWidth > marqueeSpan);
    const bool animActive = hasVfdEq || hasScrollingMarquee;
    const bool animDue = animActive && (now - gLastAnimUpload >= 0.05);
    if(!gTextureDirty && hash == gLastHash && !animDue) return;
    if(!EnsureTexture()) return;
    RadioBoardUi::Render(state, gPixels);
    uint8_t *dst = RwRasterLock(gRaster, 0, rwRASTERLOCKWRITE | rwRASTERLOCKNOFETCH);
    if(dst != nil) {
        std::memcpy(dst, gPixels, sizeof(gPixels));
        RwRasterUnlock(gRaster);
        gLastHash = hash;
        gLastAnimUpload = now;
        gTextureDirty = false;
    }
}

void PushQuad(std::vector<RwIm3DVertex> &verts, std::vector<RwImVertexIndex> &idx,
              const CVector &a, const CVector &b, const CVector &c, const CVector &d,
              uint8_t cr, uint8_t cg, uint8_t cb) {
    RwImVertexIndex base = (RwImVertexIndex)verts.size();
    const CVector pts[4] = { a, b, c, d };
    for(int i = 0; i < 4; ++i) {
        RwIm3DVertex v{};
        RwIm3DVertexSetPos(&v, pts[i].x, pts[i].y, pts[i].z);
        RwIm3DVertexSetRGBA(&v, cr, cg, cb, 255);
        verts.push_back(v);
    }
    for(int i : { 0, 1, 2, 0, 2, 3 }) idx.push_back((RwImVertexIndex)(base + i));
}

void RenderHousing(const Plane &p, RadioBoardUi::DashboardStyle style) {
    const float hw = p.width * 0.5f;
    const float hh = p.width * 0.25f;
    const float zFront = 0.0f;
    const float zBack = -0.014f * (p.width / 0.40f);
    const uint8_t cr = (style == RadioBoardUi::DashboardStyle::LoveSonicVfd) ? 34 : 26;
    const uint8_t cg = (style == RadioBoardUi::DashboardStyle::LoveSonicVfd) ? 38 : 28;
    const uint8_t cb = (style == RadioBoardUi::DashboardStyle::LoveSonicVfd) ? 44 : 31;
    const uint8_t br = (uint8_t)(cr * 2 / 3), bg = (uint8_t)(cg * 2 / 3), bb = (uint8_t)(cb * 2 / 3);

    const CVector flt = p.origin - p.right * hw + p.up * hh + p.normal * zFront;
    const CVector frt = p.origin + p.right * hw + p.up * hh + p.normal * zFront;
    const CVector frb = p.origin + p.right * hw - p.up * hh + p.normal * zFront;
    const CVector flb = p.origin - p.right * hw - p.up * hh + p.normal * zFront;
    const CVector blt = p.origin - p.right * hw + p.up * hh + p.normal * zBack;
    const CVector brt = p.origin + p.right * hw + p.up * hh + p.normal * zBack;
    const CVector brb = p.origin + p.right * hw - p.up * hh + p.normal * zBack;
    const CVector blb = p.origin - p.right * hw - p.up * hh + p.normal * zBack;

    std::vector<RwIm3DVertex> verts;
    std::vector<RwImVertexIndex> idx;
    verts.reserve(20);
    idx.reserve(30);
    PushQuad(verts, idx, flt, frt, brt, blt, (uint8_t)(cr + 10), (uint8_t)(cg + 10), (uint8_t)(cb + 10)); // top
    PushQuad(verts, idx, blb, brb, frb, flb, br, bg, bb);               // bottom
    PushQuad(verts, idx, blt, flt, flb, blb, cr, cg, cb);               // left
    PushQuad(verts, idx, frt, brt, brb, frb, cr, cg, cb);               // right
    PushQuad(verts, idx, brt, blt, blb, brb, br, bg, bb);               // back

    if(GameRender::BeginImmediate3D(verts.data(), verts.size(), nil,
                                    rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
                                    GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
        GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx.data(), idx.size());
        GameRender::EndImmediate3D();
    }
}
}
const char *MenuStatus() { return notice; }
void CloseEditor() { edit=false; }
bool Interacting() { return interacting; }
unsigned InteractingHands() { return interactingHands; }
bool IsPointingHand(int hand) { return hand >= 0 && hand < 2 && (pointingHands & (1u << hand)) != 0; }
bool TouchEnabled() { Plane p; return BuildPlane(p); }
bool RayHitDistance(int hand, float &distanceOut) {
    Plane p; if(!BuildPlane(p)) return false;
    if(OculusVR::IsImmersiveSteeringHandleGrabbed(hand) || OculusVR::IsTrackedWeaponHeld(hand)) return false;
    const auto &aim=androidgame::GetPadInput().aimPose[hand];
    if(!aim.valid) return false;
    float right[3],up[3],forward[3],origin[3];
    if(!rw::vulkan::playPoseToFirstPersonWorld(aim.position,aim.orientation,right,up,forward,origin)) return false;
    CVector delta=CVector(origin[0],origin[1],origin[2])-p.origin;
    CVector dir(forward[0],forward[1],forward[2]);
    float oz=DotProduct(delta,p.normal), dz=DotProduct(dir,p.normal);
    float px,py;
    if(!RadioBoard::Intersect(DotProduct(delta,p.right),DotProduct(delta,p.up),oz,
       DotProduct(dir,p.right),DotProduct(dir,p.up),dz,p.width,px,py)) return false;
    distanceOut=-oz/dz;
    return true;
}
void SetBlockedHands(unsigned hands) { blockedHandsMask=hands; }
bool Update(bool blocked) {
    Load(); const auto &input=androidgame::GetPadInput();
    double now=Now(); bool tap=false;
    Plane plane;
    const bool inCarRadio = BuildPlane(plane);
    const bool available = !blocked && inCarRadio;
    if(QuestAudio::IsDashboardRadio3DEnabled()){
        if(inCarRadio){
            if(CVehicle *veh = FindPlayerVehicle())
                lastRadioVehicleHandle = CPools::GetVehicleRef(veh);
            CVector local, localR;
            QuestAudio::TranslateEntity(plane.origin, local);
            QuestAudio::TranslateEntity(plane.origin + plane.right, localR);
            const CVector dashRight = localR - local;
            const QuestAudioDsp::DashboardRadioGains gains =
                QuestAudioDsp::ComputeDashboardRadioPan(local.x, local.y);
            QuestAudio::SetDashboardRadioBalance(gains.leftGain, gains.rightGain);
            const float pos[3] = { local.x, local.y, local.z };
            const float rightAxis[3] = { dashRight.x, dashRight.y, dashRight.z };
            QuestAudio::SetSpatialRadioPose(true, pos, 0.0f, 1.0f, rightAxis);
        } else {
            bool exteriorSpatial = false;
            if(lastRadioVehicleHandle >= 0 && SampleManager.IsStreamPlaying(0)){
                CVehicle *lastVeh = CPools::GetVehiclePool()->GetAt(lastRadioVehicleHandle);
                if(lastVeh != nil){
                    const CVector worldPos = lastVeh->GetPosition();
                    CVector local;
                    QuestAudio::TranslateEntity(worldPos, local);
                    const float dist = local.Magnitude();
                    if(dist > 0.3f && dist < 12.0f){
                        const float lin = std::max(0.0f, std::min(1.0f, (12.0f - dist) / 10.5f));
                        const float distGain = lin * lin;
                        float occ = 0.52f;
                        if(lastVeh->IsBoat() || lastVeh->IsBike()){
                            occ = 0.08f;
                        }else if(lastVeh->IsCar()){
                            CAutomobile *car = static_cast<CAutomobile *>(lastVeh);
                            const int mid = lastVeh->GetModelIndex();
                            const bool openTop = mid == MI_BANSHEE || mid == MI_BFINJECT ||
                                mid == MI_STALLION || mid == MI_DODO;
                            const bool doorOpen =
                                car->Damage.GetDoorStatus(DOOR_FRONT_LEFT) == DOOR_STATUS_MISSING ||
                                car->Damage.GetDoorStatus(DOOR_FRONT_RIGHT) == DOOR_STATUS_MISSING ||
                                car->Doors[DOOR_FRONT_LEFT].GetAngleOpenRatio() > 0.12f ||
                                car->Doors[DOOR_FRONT_RIGHT].GetAngleOpenRatio() > 0.12f;
                            occ = openTop ? 0.15f : (doorOpen ? 0.24f : 0.56f);
                        }
                        const float pos[3] = { local.x, local.y, local.z };
                        QuestAudio::SetSpatialRadioPose(true, pos, occ, distGain);
                        const QuestAudioDsp::DashboardRadioGains gains =
                            QuestAudioDsp::ComputeDashboardRadioPan(local.x, local.y, 0.85f);
                        QuestAudio::SetDashboardRadioBalance(gains.leftGain * distGain, gains.rightGain * distGain);
                        exteriorSpatial = true;
                    }
                }else{
                    lastRadioVehicleHandle = -1;
                }
            }
            if(!exteriorSpatial){
                QuestAudio::SetSpatialRadioPose(false, nullptr, 0.0f, 1.0f);
                QuestAudio::SetDashboardRadioBalance(1.0f, 1.0f);
            }
        }
    } else {
        QuestAudio::SetSpatialRadioPose(false, nullptr, 0.0f, 1.0f);
    }
    bool x=available && input.x;
    if(x && !xDown) xSince=now;
    if(!x && xDown && available && now-xSince<.30) tap=true;
    const bool laserRequested=available && x && now-xSince>=.30;
    laserActive=false;
    interactingHands=0;
    pointingHands=0;
    xDown=x; hover=-1;
    bool activated=false;
    for(int hand=0;hand<2;++hand) {
        bool trigger=(hand?input.rightTrigger:input.leftTrigger)>=.55f;
        const auto &aim=input.aimPose[hand];
        // The wheel keeps ownership of a grabbed hand for both touch and laser.
        // Still seed trigger edges so releasing the wheel cannot click the UI.
        if(OculusVR::IsImmersiveSteeringHandleGrabbed(hand) || (blockedHandsMask & (1u<<hand))) {
            touch[hand].Reset(); triggerDown[hand]=trigger; continue;
        }
        // A. Direct fingertip touch (always active)
        CVector tip;
        if(available && !OculusVR::IsTrackedWeaponHeld(hand) && OculusVR::GetTrackedIndexTip(hand,&tip)) {
            CVector delta=tip-plane.origin; int nearbyControl=-1;
            const float dx=DotProduct(delta,plane.right), dy=DotProduct(delta,plane.up), dz=DotProduct(delta,plane.normal);
            if(fabsf(dx)<=plane.width*0.70f && fabsf(dy)<=plane.width*0.45f && dz>=-0.05f && dz<=0.25f)
                pointingHands|=1u<<hand;
            int press=touch[hand].Update(dx,dy,dz,plane.width,nearbyControl);
            if(nearbyControl>=0) { hover=nearbyControl; interactingHands|=1u<<hand; pointingHands|=1u<<hand; }
            if(press>=0 && !activated) {
                androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_UI_CLICK, 1.0f);
                Activate(press); activated=true;
            }
        } else touch[hand].Reset();
        // B. Hold-X laser pointer (coexists with direct touch)
        if(laserRequested && !OculusVR::IsTrackedWeaponHeld(hand)) {
            laserActive=true;
            interactingHands|=1u<<hand;
            pointingHands|=1u<<hand;
            if(!aim.valid) { triggerDown[hand]=trigger; continue; }
            float right[3],up[3],forward[3],origin[3];
            if(rw::vulkan::playPoseToFirstPersonWorld(aim.position,aim.orientation,right,up,forward,origin)) {
                CVector delta=CVector(origin[0],origin[1],origin[2])-plane.origin;
                CVector dir(forward[0],forward[1],forward[2]); float px,py;
                if(RadioBoard::Intersect(DotProduct(delta,plane.right),DotProduct(delta,plane.up),DotProduct(delta,plane.normal),
                   DotProduct(dir,plane.right),DotProduct(dir,plane.up),DotProduct(dir,plane.normal),plane.width,px,py)) {
                    int hit=RadioBoard::Hit(px,py); if(hit>=0) {
                        hover=hit; if(trigger && !triggerDown[hand] && !activated) {
                            androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_UI_CLICK, 1.0f);
                            Activate(hit); activated=true;
                        }
                    }
                }
            }
        }
        // Seed while blocked too; held acceleration cannot become a UI click.
        triggerDown[hand]=trigger;
    }
    interacting=interactingHands!=0;
    // Preserve the original X station shortcut when the board is hidden or
    // third person is active. These paths intentionally use an ordinary edge.
    static bool fallbackDown=false;
    if(!available && !blocked && Vehicle()) tap=input.x && !fallbackDown;
    fallbackDown=input.x;
    return tap;
}
void SuppressDriving(CControllerState *state) { if(interacting && state) state->Clear(); }
void MenuRow(int row,char *text,int length) {
    Load(); Placement p=edit?draft:TargetPlacement();
    if(row==0) snprintf(text,length,"RADIO BOARD  < %s >",visible?"VISIBLE":"HIDDEN");
    else if(row==1) snprintf(text,length,"EDIT  < %s >",modelTarget?(modelId>=0?GetVrVehicleModelName(modelId):"ENTER VEHICLE"):"GLOBAL");
    else if(row>=2 && row<=8) snprintf(text,length,"%s  < %+d %s >",labels[row-2],p.v[row-2],row<5?"MM":row<8?"DEG":"%");
    else {
        const char *rows[]={"SAVE PLACEMENT","CANCEL UNSAVED CHANGES","RESET TARGET TO INHERITED DEFAULT","EXPORT THIS VEHICLE PLACEMENT","RESCAN MUSIC LIBRARY","BACK TO SETTINGS"};
        snprintf(text,length,"%s",rows[row-9]);
    }
}
void MenuAction(int row,int direction) {
    Load();
    if(row==0) { visible=!visible; WritePrivateProfileStringA("RadioBoard","Visible",visible?"1":"0",personal.c_str()); }
    else if(row==1) { CloseEditor(); modelTarget=!modelTarget; }
    else if(row>=2 && row<=8) {
        if(modelTarget && modelId<0) return;
        BeginEdit(); int i=row-2; draft.v[i]=RadioBoard::ClampValue(i,draft.v[i]+direction*(i<3?5:i<6?1:5));
    } else if(row==9) { BeginEdit(); SavePlacement(); }
    else if(row==10) { CloseEditor(); snprintf(notice,sizeof(notice),"UNSAVED CHANGES CANCELLED"); }
    else if(row==11) { if(modelTarget && modelId<0) return; BeginEdit(); draft=Placement(); draft.owned=false;
        // Clearing ownership uses the same atomic personal-file save path.
        Placement inherited=modelTarget?RadioBoard::Resolve(Placement(),global,bundledModel,bundledGlobal):bundledGlobal;
        draft=inherited; SavePlacement(false);
    } else if(row==12) {
        if(modelId<0) { snprintf(notice,sizeof(notice),"ENTER A VEHICLE TO EXPORT"); return; }
        std::string path=std::string(platform::gameDataRoot())+"/radio_board_export.ini",temp=path+".tmp";
        remove(temp.c_str()); Placement p=Resolved(); p.owned=true;
        if(Write(temp,modelId,p) && rename(temp.c_str(),path.c_str())==0) snprintf(notice,sizeof(notice),"EXPORTED SAVED MODEL %d",modelId);
        else snprintf(notice,sizeof(notice),"EXPORT FAILED");
    } else if(row==13) QuestMusic::Rescan();
}
void Shutdown() {
    if(gTexture != nil) {
        RwTextureDestroy(gTexture);
        gTexture = nil;
        gRaster = nil;
    } else if(gRaster != nil) {
        RwRasterDestroy(gRaster);
        gRaster = nil;
    }
    gLastHash = 0;
    gTextureDirty = true;
}
void Render() {
    Plane p; if(!BuildPlane(p)) return;
    CVehicle *v = Vehicle(); if(!v) return;
    const int vehModel = v->GetModelIndex();
    auto *vehInfo = (CVehicleModelInfo*)CModelInfo::GetModelInfo(vehModel);
    const int vehClass = vehInfo ? vehInfo->m_vehicleClass : -1;
    const RadioBoardUi::DashboardStyle style = RadioBoardUi::StyleForVehicle(vehModel, vehClass, v->IsBoat());

    const double now = Now();
    const int station = MusicManager.GetRadioInCar();
    const bool custom = MusicManager.GetNextTrack() == USERTRACK;
    const bool paused = custom && QuestMusic::UserPaused();
    const bool police = MusicManager.UsesPoliceRadio(v) || station == 10;
    const bool radioOff = (station < 0 || station >= 11);
    const char *rawTitle = custom ? QuestMusic::Title() : "LIBERTY CITY RADIO";
    std::string titleGlyphs = RadioTitle::Glyphs(rawTitle ? rawTitle : "");
    if(titleGlyphs != gMarqueePrev) {
        gMarqueePrev = titleGlyphs;
        gMarqueeStart = now;
    }

    RadioBoardUi::RenderState uiState;
    uiState.style = style;
    uiState.stationIndex = (station >= 0 && station < 12) ? station : 11;
    uiState.stationName = StationName();
    uiState.trackTitle = rawTitle;
    uiState.volumePercent = FrontEndMenuManager.m_PrefsMusicVolume * 100 / 127;
    uiState.libraryStatus = QuestMusic::Status();
    uiState.notice = notice;
    uiState.hoverButton = hover;
    uiState.isCustomStation = custom;
    uiState.isPaused = paused;
    uiState.isPoliceRadio = police;
    uiState.isRadioOff = radioOff;
    uiState.isPlacementPreview = edit;
    uiState.animTimeSec = now;
    uiState.marqueeElapsedSec = now - gMarqueeStart;

    UploadTextureIfNeeded(uiState, now);

    const RwRenderState states[] = {
        rwRENDERSTATETEXTURERASTER,
        rwRENDERSTATEVERTEXALPHAENABLE,
        rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE,
        rwRENDERSTATECULLMODE,
        rwRENDERSTATETEXTUREFILTER
    };
    void *old[6] = {};
    for(int i = 0; i < 6; ++i) RwRenderStateGet(states[i], &old[i]);
    RwRenderStateSet(states[0], nil);
    RwRenderStateSet(states[1], (void*)FALSE);
    RwRenderStateSet(states[2], (void*)TRUE);
    RwRenderStateSet(states[3], (void*)TRUE);
    RwRenderStateSet(states[4], (void*)rwCULLMODECULLNONE);
    RwRenderStateSet(states[5], (void*)(intptr_t)rwFILTERNEAREST);

    RenderHousing(p, style);

    if(gRaster != nil) {
        const float hw = p.width * 0.5f;
        const float hh = p.width * 0.25f;
        const float zFace = 0.0005f;
        const CVector pts[4] = {
            p.origin - p.right * hw + p.up * hh + p.normal * zFace,
            p.origin + p.right * hw + p.up * hh + p.normal * zFace,
            p.origin + p.right * hw - p.up * hh + p.normal * zFace,
            p.origin - p.right * hw - p.up * hh + p.normal * zFace
        };
        const float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
        const float vs[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
        RwIm3DVertex quad[4]{};
        for(int i = 0; i < 4; ++i) {
            RwIm3DVertexSetPos(&quad[i], pts[i].x, pts[i].y, pts[i].z);
            RwIm3DVertexSetRGBA(&quad[i], 255, 255, 255, 255);
            RwIm3DVertexSetU(&quad[i], us[i]);
            RwIm3DVertexSetV(&quad[i], vs[i]);
        }
        RwImVertexIndex qidx[6] = { 0, 1, 2, 0, 2, 3 };
        RwRenderStateSet(states[0], gRaster);
        RwRenderStateSet(states[5], (void*)(intptr_t)rwFILTERLINEARMIPLINEAR);
        if(GameRender::BeginImmediate3D(quad, 4, nil,
                                        rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV,
                                        GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
            GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, qidx, 6);
            GameRender::EndImmediate3D();
        }
        RwRenderStateSet(states[0], nil);
        RwRenderStateSet(states[5], (void*)(intptr_t)rwFILTERNEAREST);
    }

    RwIm3DVertex rays[4]{}; int rayCount = 0;
    std::vector<RwIm3DVertex> dotVerts;
    std::vector<RwImVertexIndex> dotIndices;
    if(laserActive) for(int hand = 0; hand < 2; ++hand) {
        const auto &aim = androidgame::GetPadInput().aimPose[hand];
        if(!(interactingHands & (1u << hand)) || !aim.valid ||
           OculusVR::IsImmersiveSteeringHandleGrabbed(hand) || OculusVR::IsTrackedWeaponHeld(hand)) continue;
        float right[3], up[3], forward[3], origin[3];
        if(!rw::vulkan::playPoseToFirstPersonWorld(aim.position, aim.orientation, right, up, forward, origin)) continue;
        CVector from(origin[0], origin[1], origin[2]), dir(forward[0], forward[1], forward[2]), delta = from - p.origin;
        CVector end = from + dir;
        float px, py;
        if(RadioBoard::Intersect(DotProduct(delta, p.right), DotProduct(delta, p.up), DotProduct(delta, p.normal),
           DotProduct(dir, p.right), DotProduct(dir, p.up), DotProduct(dir, p.normal), p.width, px, py)) {
            end = p.origin + p.right * ((px - 256) * p.width / 512) + p.up * ((128 - py) * p.width / 512) + p.normal * .003f;
            const float hs = 3.0f * p.width / 512.0f;
            const CVector c = end + p.normal * .001f;
            PushQuad(dotVerts, dotIndices,
                     c - p.right * hs + p.up * hs, c + p.right * hs + p.up * hs,
                     c + p.right * hs - p.up * hs, c - p.right * hs - p.up * hs,
                     255, 235, 150);
        }
        RwIm3DVertexSetPos(&rays[rayCount], from.x, from.y, from.z);
        RwIm3DVertexSetRGBA(&rays[rayCount], 110, 220, 180, 255); ++rayCount;
        RwIm3DVertexSetPos(&rays[rayCount], end.x, end.y, end.z);
        RwIm3DVertexSetRGBA(&rays[rayCount], 255, 235, 150, 255); ++rayCount;
    }
    if(!dotVerts.empty() && GameRender::BeginImmediate3D(dotVerts.data(), dotVerts.size(), nil,
                                                         rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
                                                         GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
        GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, dotIndices.data(), dotIndices.size());
        GameRender::EndImmediate3D();
    }
    if(rayCount && GameRender::BeginImmediate3D(rays, rayCount, nil, rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA, GameRender::IMMEDIATE3D_DRAW_LINES)) {
        for(int i = 0; i < rayCount; i += 2) GameRender::SubmitImmediate3DLine(i, i + 1);
        GameRender::EndImmediate3D();
    }
    for(int i = 0; i < 6; ++i) RwRenderStateSet(states[i], old[i]);
}
}
#endif
