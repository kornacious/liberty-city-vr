#include "common.h"
#include "CdStream.h"
#include "ModelSets.h"
#include <initializer_list>
extern "C" bool CdStreamAddModelSetImages(const char *basePath) {
    char resolved[1024];
    if(!CdStreamAddImage(ModelSets::ResolveAssetPath(basePath,resolved,sizeof(resolved)))) return false;
    if(const char *triPack = ModelSets::TriPackArchivePath())
        if(!CdStreamAddImage(triPack)) return false;
    for (auto option : {ModelSets::TRI_PACK_PATRIOT_LIVERY, ModelSets::TRI_PACK_CUBAN_LIVERY})
        if (const char *livery = ModelSets::TriPackLiveryArchivePath(option))
            if (!CdStreamAddImage(livery)) return false;
    if(const char *radar = ModelSets::TriPackRadarArchivePath())
        if(!CdStreamAddImage(radar)) return false;
    if(const char *claude = ModelSets::TriPackClaudeArchivePath())
        if(!CdStreamAddImage(claude)) return false;
    char overlay[1024];
    if(ModelSets::IsModernActive() && ModelSets::GetModernAssetPath("models/gta3.img",overlay,sizeof(overlay)) && !CdStreamAddImage(overlay)) return false;
    if(ModelSets::IsXboxActive() && ModelSets::GetXboxAssetPath("models/gta3.img",overlay,sizeof(overlay)) && !CdStreamAddImage(overlay)) return false;
    return true;
}
