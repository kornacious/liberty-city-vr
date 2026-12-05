#include "common.h"
#include "QuestUpstate.h"
#include "QuestUpstateInventory.h"
#include "QuestUpstatePackage.h"
#include "ModelInfo.h"
#include "PlayerPed.h"
#include "World.h"
#include "Zones.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_set>
#include <map>
#include <vector>
#include <cstdio>
#include <unistd.h>
#if !defined(__ANDROID__) && (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
#include "PcvrStartup.h"
#endif
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
#include "RuntimeLog.h"
#endif

#ifdef LCVR_UPSTATE_ENGINE
static_assert(NUMBUILDINGS == 100000 && NUMOBJECTS == 10000 && NUMDUMMIES == 30000, "Upstate entity limits were not applied");
static_assert(NUMPHONES == 500 && NUM_GARAGES == 48 && NUMPICKUPS == 700, "Upstate save tables were not applied");
static_assert(NUMZONES == 100 && NUMMAPZONES == 50 && NUMAUDIOZONES == 50, "Upstate zone limits were not applied");
static_assert(NUM_PATHNODES == 32767 && NUM_PATHCONNECTIONS == 32767, "Upstate signed path limits were not applied");
#ifdef FIX_INCOMPATIBLE_SAVES
#error The legacy PC save converter must not process expanded Upstate saves
#endif
#endif

namespace QuestUpstate {
namespace {
std::string gameRoot, packageRoot;
enum TraitBit : uint8_t {
    TRAIT_DOOR = 1 << 0,
    TRAIT_TREE = 1 << 1,
    TRAIT_BANNER = 1 << 2,
    TRAIT_GLASS = 1 << 3
};
std::unordered_set<std::string> traitDoor, traitTree, traitBanner, traitGlass;
uint8_t traitMask[MODELINFOSIZE] = {};
const CBaseModelInfo *traitInfo[MODELINFOSIZE] = {};
int ruralZones[5] = {-1, -1, -1, -1, -1};
bool ruralZonesReady = false;
std::map<std::string,std::vector<uint16_t>> text;
std::string lower(std::string s) { for(char &c:s) { if(c=='\\') c='/'; if(c>='A'&&c<='Z') c+=32; } return s; }

uint8_t TraitBitFromName(const char *trait) {
    if(!trait) return 0;
    if(std::strcmp(trait, "door") == 0) return TRAIT_DOOR;
    if(std::strcmp(trait, "tree") == 0) return TRAIT_TREE;
    if(std::strcmp(trait, "banner") == 0) return TRAIT_BANNER;
    if(std::strcmp(trait, "glass") == 0) return TRAIT_GLASS;
    return 0;
}

std::unordered_set<std::string> *TraitSet(uint8_t bit) {
    switch(bit) {
    case TRAIT_DOOR: return &traitDoor;
    case TRAIT_TREE: return &traitTree;
    case TRAIT_BANNER: return &traitBanner;
    case TRAIT_GLASS: return &traitGlass;
    default: return nullptr;
    }
}
}
bool Available(const char *root) {
    if(!root || !questpackage::Installed(root)) return false;
#if defined(__ANDROID__)
    return true;
#elif defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
    try {
#ifdef LIBERTYVR_PORTABLE_ENGINE
        return questpackage::SupportsPortableEngine(pcvrstartup::ExecutableDirectory());
#else
#ifdef _WIN32
        const char *engine="libertyvr-upstate.exe";
#else
        const char *engine="libertyvr-upstate";
#endif
        const auto directory=pcvrstartup::ExecutableDirectory();
        if(!questpackage::Regular(directory/engine)) return false;
        std::ifstream capabilities(directory/"pcvr-mod-capabilities.txt");
        std::string line;
        while(std::getline(capabilities,line))
            if(line=="upstate-liberty/1" || line=="upstate-liberty/1\r") return true;
#endif
    } catch(const std::exception&) {}
    return false;
#else
    return false;
#endif
}
bool Requested(const char *root) { return root && questpackage::Enabled(root); }
bool Request(const char *root, bool enabled) {
    return Available(root) && questpackage::SetEnabled(root,enabled);
}
bool Initialize(const char *root) {
    if(!Active()) return true;
    if(!questpackage::CanActivate(root)) return false;
    gameRoot=root; while(!gameRoot.empty()&&gameRoot.back()=='/') gameRoot.pop_back();
    packageRoot=gameRoot+"/mods/upstate-liberty/";
    traitDoor.clear(); traitTree.clear(); traitBanner.clear(); traitGlass.clear();
    std::memset(traitMask, 0, sizeof(traitMask));
    std::memset(traitInfo, 0, sizeof(traitInfo));
    ruralZonesReady = false;
    text.clear();
    FILE *f=fopen((packageRoot+"data/modelTraits.dat").c_str(),"rt");
    char line[1024];
    uint8_t sectionBit = 0;
    if(f) {
        while(fgets(line,sizeof(line),f)) {
            char word[128]; if(sscanf(line,"%127s",word)!=1||word[0]=='#') continue;
            if(uint8_t bit = TraitBitFromName(word)) sectionBit = bit;
            else if(!strcmp(word,"end")) sectionBit = 0;
            else if(auto *set = TraitSet(sectionBit)) set->insert(lower(word));
        }
        fclose(f);
    }
    f=fopen((packageRoot+"CLEO/CLEO_TEXT/ul_text.fxt").c_str(),"rt");
    if(f) {
        while(fgets(line,sizeof(line),f)) {
            char *value=strpbrk(line," \t"); if(!value||line[0]=='#'||line[0]=='\0') continue;
            *value++=0; while(*value==' '||*value=='\t') ++value;
            value[strcspn(value,"\r\n")]=0;
            std::vector<uint16_t> wide; for(const unsigned char *p=(unsigned char*)value;*p;++p) wide.push_back(*p);
            wide.push_back(0); text[line]=std::move(wide);
        }
        fclose(f);
    }
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
    __android_log_print(ANDROID_LOG_INFO,"LibertyVR","Upstate overlay ready: %zu pinned files, %zu FXT entries; expanded save profile",sizeof(questpackage::UpstateFiles)/sizeof(questpackage::UpstateFiles[0]),text.size());
#endif
    return true;
}
const char *Resolve(const char *path,char *out,size_t capacity) {
    if(!Active()||packageRoot.empty()||!path||!*path||!out||!capacity) return path;
    char cwd[2048]; if(!getcwd(cwd,sizeof(cwd))) return path;
    if(const char *relative=questpackage::RelativeFile(gameRoot,cwd,path)) {
        std::string resolved=packageRoot+relative;
        if(resolved.size()+1>capacity) return path;
        memcpy(out,resolved.c_str(),resolved.size()+1); return out;
    }
    return path;
}
bool IsAssetPath(const char *path) {
    return Active() && questpackage::IsPackageAssetPath(gameRoot,path);
}
bool HasTrait(int id,const char *trait) {
    if(!Active()||!trait||id<0||id>=MODELINFOSIZE) return false;
    const uint8_t bit=TraitBitFromName(trait); if(!bit) return false;
    CBaseModelInfo *info=CModelInfo::GetModelInfo(id); if(!info) return false;
    if(traitInfo[id]!=info) {
        uint8_t mask=0;
        const char *modelName=info->GetModelName();
        if(modelName) {
            const auto name=lower(modelName);
            if(traitDoor.find(name)!=traitDoor.end()) mask|=TRAIT_DOOR;
            if(traitTree.find(name)!=traitTree.end()) mask|=TRAIT_TREE;
            if(traitBanner.find(name)!=traitBanner.end()) mask|=TRAIT_BANNER;
            if(traitGlass.find(name)!=traitGlass.end()) mask|=TRAIT_GLASS;
        }
        traitMask[id]=mask;
        traitInfo[id]=info;
    }
    return (traitMask[id]&bit)!=0;
}
bool HasNameTrait(const char *modelName,const char *trait) {
    if(!Active()||!modelName) return false;
    const auto *set=TraitSet(TraitBitFromName(trait)); if(!set) return false;
    return set->find(lower(modelName))!=set->end();
}
uint16_t *Text(const char *key) { if(!Active()||!key) return nullptr; auto it=text.find(key); return it==text.end()?nullptr:it->second.data(); }
bool RuralRubbish() {
    if(!Active()) return false;
    CPlayerPed *player=FindPlayerPed(); if(!player) return false;
    if(!ruralZonesReady) {
        const char *labels[]={"UL_ZON0","GT_ZON0","BAXTER","WARSAW","CARRIN"};
        for(int i=0;i<5;i++) ruralZones[i]=CTheZones::FindZoneByLabelAndReturnIndex(labels[i]);
        if(ruralZones[0]>=0) ruralZonesReady=true;
    }
    bool inside=false;
    for(int i=0;i<5;i++) { int id=ruralZones[i]; if(id<0) continue;
        CZone *zone=CTheZones::GetZone(id); bool hit=zone&&CTheZones::PointLiesWithinZone(&player->GetPosition(),zone);
        if(i==0) inside=hit; else if(hit) return false;
    }
    return inside;
}
}
