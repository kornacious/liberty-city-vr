
#include "common.h"

#include "ModelSets.h"
#include "QuestUpstate.h"
#include "VrModLoader.h"
#include "AssetVariants.h"
#include "crossplatform.h"
#include "VehiclePlacement.h"
#if defined(_WIN32) && (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
#include "PcTriPack.h"
#define LCVR_PC_TRI_PACK
#endif

#ifdef __ANDROID__
#include "QuestAstcCache.h"
#include "QuestPackageHash.h"
#include "vulkan/rwvk.h"
#include <atomic>
#elif defined(RW_VULKAN)
#include "QuestBc7Cache.h"
#include "QuestPackageHash.h"
#include "vulkan/rwvk.h"
#include <atomic>
#endif

#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
#include "platform_android.h"
#include "RuntimeLog.h"
#define ALOG(...) __android_log_print(ANDROID_LOG_INFO, "LibertyVR", __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LibertyVR", __VA_ARGS__)
#else
#define ALOG(...) ((void)0)
#define ALOGE(...) ((void)0)
#endif

#ifdef _WIN32
#include <windows.h>
#define MODELSET_STRICMP _stricmp
#define MODELSET_STRNICMP _strnicmp
#else
#include <sys/stat.h>
#include <strings.h>
#define MODELSET_STRICMP strcasecmp
#define MODELSET_STRNICMP strncasecmp
#endif

namespace ModelSets
{
namespace
{
eModelSet gActiveModelSet = MODEL_SET_CLASSIC;
eModelSet gRequestedModelSet = MODEL_SET_CLASSIC;
bool gInitialized;
bool gModernArchivePairAvailable;
bool gXboxAvailable;
bool gOriginalXboxProfiles[MODEL_SET_COUNT];
bool gOriginalXboxAudioAvailable;
bool gXboxParticlesAvailable;
enum { MAX_VEGETATION_MODELS = 512, MAX_MANIFEST_MODEL_NAME = 24 };
char gVegetationModels[MODEL_SET_COUNT][MAX_VEGETATION_MODELS][MAX_MANIFEST_MODEL_NAME] = {};
int gNumVegetationModels[MODEL_SET_COUNT];
bool gVegetationManifestAvailable[MODEL_SET_COUNT];
char gGameRoot[1024] = {};
char gSettingsPath[1024] = {};
std::string gContentRoot;
bool gPcAvailable;
#ifdef LCVR_PC_TRI_PACK
std::string gTriPackRoot, gTriPackArchive, gTriPackRadarArchive, gTriPackClaudeArchive;
bool gTriPackAvailable, gTriPackRequested, gTriPackActive;
bool gTriPackPoliceBetaRequested, gTriPackPoliceBetaActive;
bool gTriPackHudRequested, gTriPackHudActive;
bool gTriPackFontsRequested, gTriPackFontsActive;
bool gTriPackParticlesRequested, gTriPackParticlesActive;
bool gTriPackClaudeRequested, gTriPackClaudeActive;
bool gTriPackWeaponsRequested, gTriPackWeaponsActive;
constexpr const char *TriPackVehicleKeys[] = {"TriPackPatriotLivery", "TriPackCubanLivery", "TriPackVehicleData"};
constexpr int TriPackVehicleChoices[] = {6, 2, 2};
int gTriPackVehicleRequested[TRI_PACK_VEHICLE_OPTION_COUNT];
int gTriPackVehicleActive[TRI_PACK_VEHICLE_OPTION_COUNT];
std::string gTriPackLiveryArchives[2];
int gTriPackBatch;
#endif

#ifdef __ANDROID__
bool gAstcRequested;
bool gAstcConfigured;
bool gAstcCacheAvailable[2];
QuestAstcCache::Index gAstcCache;

rw::Raster *LoadAstcTexture(rw::Stream *stream, rw::uint32 start, rw::uint32 size,
	rw::int32 width, rw::int32 height)
{
	// The Vulkan device is initialized by the time the first native texture is read.
	static const bool supported = rw::vulkan::deviceSupportsAstc6x6();
	const rw::uint32 rasterStart = stream->tell();
	if(!supported || size < 88 || size > 64 * 1024 * 1024 ||
	   start > INT32_MAX || size > rw::uint32(INT32_MAX) - start ||
	   rasterStart != start + 88)
		return nullptr;

	questpackage::Sha256 hash;
	uint8_t buffer[4096];
	stream->seek(rw::int32(start), SEEK_SET);
	for(rw::uint32 remaining = size; remaining;){
		const auto bytes = std::min(remaining, rw::uint32(sizeof(buffer)));
		if(stream->read8(buffer, bytes) != bytes){
			stream->seek(rw::int32(rasterStart), SEEK_SET);
			return nullptr;
		}
		hash.update(buffer, bytes);
		remaining -= bytes;
	}
	const auto *entry = gAstcCache.Find(hash.finish());
	std::vector<uint8_t> blocks;
	if(entry && entry->width == width && entry->height == height &&
	   rw::vulkan::deviceSupportsAstcBlock(entry->blockDim) &&
	   gAstcCache.Read(*entry, blocks)){
		rw::bool32 effectiveAlpha = entry->alpha ? 1 : 0;
		rw::bool32 alphaRangeValid = 0;
		rw::uint8 minAlpha = 0, maxAlpha = 255;
		if(entry->HasAlphaRange()){
			// LCVASTC2 precomputes exact alpha bounds across all mip levels offline,
			// avoiding a runtime D3D8 re-read and CPU decompression on the streaming thread.
			if(entry->minAlpha == 255){
				effectiveAlpha = 0;
			}else{
				effectiveAlpha = 1;
				alphaRangeValid = 1;
				minAlpha = entry->minAlpha > 4 ? uint8_t(entry->minAlpha - 4) : 0;
				maxAlpha = entry->maxAlpha < 251 ? uint8_t(entry->maxAlpha + 4) : 255;
			}
		}else if(entry->alpha && size <= 4u * 1024u * 1024u){
			std::vector<uint8_t> sourceBytes(size);
			stream->seek(rw::int32(start), SEEK_SET);
			if(stream->read8(sourceBytes.data(), size) == size){
				uint8_t rawMin = 0, rawMax = 255;
				if(QuestAstcCache::AnalyzeD3d8AlphaRange(sourceBytes.data(), size, rawMin, rawMax)){
					if(rawMin == 255){
						effectiveAlpha = 0;
					}else{
						alphaRangeValid = 1;
						minAlpha = rawMin > 4 ? uint8_t(rawMin - 4) : 0;
						maxAlpha = rawMax < 251 ? uint8_t(rawMax + 4) : 255;
					}
				}
			}
		}
		if(auto *raster = rw::vulkan::rasterFromAstc(width, height, entry->blockDim, effectiveAlpha, blocks.data(),
			entry->size, entry->levelSizes.data(), entry->levels,
			alphaRangeValid, minAlpha, maxAlpha, entry->HasAlphaWeightedMips() ? 1 : 0)){
			static std::atomic_flag reported = ATOMIC_FLAG_INIT;
			if(!reported.test_and_set(std::memory_order_relaxed))
				ALOG("Quest ASTC texture cache v%u upload active.", unsigned(gAstcCache.FormatVersion()));
			return raster;
		}
	}
	stream->seek(rw::int32(rasterStart), SEEK_SET);
	return nullptr;
}
#elif defined(RW_VULKAN)
bool gBc7Configured;
QuestBc7Cache::Index gBc7Cache;

rw::Raster *LoadBc7Texture(rw::Stream *stream, rw::uint32 start, rw::uint32 size,
	rw::int32 width, rw::int32 height)
{
	static const bool supported = rw::vulkan::deviceSupportsBc7();
	const rw::uint32 rasterStart = stream->tell();
	if(!supported || size < 88 || size > 64 * 1024 * 1024 ||
	   start > INT32_MAX || size > rw::uint32(INT32_MAX) - start ||
	   rasterStart != start + 88)
		return nullptr;

	questpackage::Sha256 hash;
	uint8_t buffer[4096];
	stream->seek(rw::int32(start), SEEK_SET);
	for(rw::uint32 remaining = size; remaining;){
		const auto bytes = std::min(remaining, rw::uint32(sizeof(buffer)));
		if(stream->read8(buffer, bytes) != bytes){
			stream->seek(rw::int32(rasterStart), SEEK_SET);
			return nullptr;
		}
		hash.update(buffer, bytes);
		remaining -= bytes;
	}
	const auto *entry = gBc7Cache.Find(hash.finish());
	std::vector<uint8_t> blocks;
	if(entry && entry->width == width && entry->height == height &&
	   gBc7Cache.Read(*entry, blocks)){
		rw::bool32 effectiveAlpha = entry->alpha ? 1 : 0;
		rw::bool32 alphaRangeValid = 0;
		rw::uint8 minAlpha = 0, maxAlpha = 255;
		if(entry->HasAlphaRange()){
			if(entry->minAlpha == 255){
				effectiveAlpha = 0;
			}else{
				effectiveAlpha = 1;
				alphaRangeValid = 1;
				minAlpha = entry->minAlpha > 4 ? uint8_t(entry->minAlpha - 4) : 0;
				maxAlpha = entry->maxAlpha < 251 ? uint8_t(entry->maxAlpha + 4) : 255;
			}
		}
		if(auto *raster = rw::vulkan::rasterFromBc7(width, height, effectiveAlpha, blocks.data(),
			entry->size, entry->levelSizes.data(), entry->levels,
			alphaRangeValid, minAlpha, maxAlpha, entry->HasAlphaWeightedMips() ? 1 : 0)){
			static std::atomic_flag reported = ATOMIC_FLAG_INIT;
			if(!reported.test_and_set(std::memory_order_relaxed))
				ALOG("PCVR BC7 texture cache upload active (%zu entries).", gBc7Cache.Count());
			return raster;
		}
	}
	stream->seek(rw::int32(rasterStart), SEEK_SET);
	return nullptr;
}
#endif

const char *const gCategoryNames[MODEL_CATEGORY_COUNT] = {
	"WORLD / BUILDINGS",
	"VEGETATION / PALMS",
	"VEHICLES",
	"PEDESTRIANS",
	"WEAPONS"
};

bool FileExists(const char *path)
{
	if(!path || path[0] == '\0')
		return false;
#ifdef _WIN32
	const DWORD attributes = GetFileAttributesA(path);
	return attributes != INVALID_FILE_ATTRIBUTES &&
		(attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
	struct stat st;
	if(stat(path, &st) == 0 && S_ISREG(st.st_mode))
		return true;
	FILE *file = fcaseopen(path, "rb");
	if(!file)
		return false;
	fclose(file);
	return true;
#endif
}

void NormalizeRoot(const char *root)
{
	gGameRoot[0] = '\0';
	if(root && root[0] != '\0')
		strncpy(gGameRoot, root, sizeof(gGameRoot)-1);
	gGameRoot[sizeof(gGameRoot)-1] = '\0';
	const size_t length = strlen(gGameRoot);
	if(length > 0 && gGameRoot[length-1] != '\\' &&
	   gGameRoot[length-1] != '/'){
		if(length+1 < sizeof(gGameRoot)){
			#ifdef _WIN32
			gGameRoot[length] = '\\';
			#else
			gGameRoot[length] = '/';
			#endif
			gGameRoot[length+1] = '\0';
		}
	}
	#ifndef _WIN32
	for(char *cursor = gGameRoot; *cursor; cursor++)
		if(*cursor == '\\')
			*cursor = '/';
	#endif
}

void FindSettingsPath()
{
#ifdef LIBERTYVR_PORTABLE_ENGINE
    snprintf(gSettingsPath, sizeof(gSettingsPath), "%s/vr_settings.ini", platform::configurationRoot());
#else
    snprintf(gSettingsPath, sizeof(gSettingsPath), "%svr_settings.ini", gGameRoot);
#endif
}
bool IsSafeModelsPath(const char *path)
{
	if(!path || path[0] == '\0' || path[1] == ':')
		return false;
	if(path[0] == '\\' || path[0] == '/')
		return false;
	if(strstr(path, "..") != nil)
		return false;
	return MODELSET_STRICMP(path, "data\\default.ide") == 0 ||
		MODELSET_STRICMP(path, "data/particle.cfg") == 0 ||
		MODELSET_STRICMP(path, "data\\particle.cfg") == 0 ||
		MODELSET_STRNICMP(path, "neo/", 4) == 0 ||
		MODELSET_STRICMP(path, "data/default.ide") == 0 ||
		MODELSET_STRNICMP(path, "models\\", 7) == 0 ||
		MODELSET_STRNICMP(path, "models/", 7) == 0 ||
		MODELSET_STRNICMP(path, "txd\\", 4) == 0 ||
		MODELSET_STRNICMP(path, "txd/", 4) == 0 ||
		MODELSET_STRNICMP(path, "data\\maps\\", 10) == 0 ||
		MODELSET_STRNICMP(path, "data/maps/", 10) == 0;
}

void BuildOverlayPath(eModelSet modelSet, const char *relativePath, char *destination, size_t size)
{
    const std::string root=assetvariants::ContentRoot(gGameRoot,modelSet==MODEL_SET_CLASSIC?0:1);
    snprintf(destination,size,"%s/%s",root.c_str(),relativePath);
    for(char *p=destination;*p;++p)if(*p=='\\')*p='/';
}
bool IsGta3ArchivePath(const char *relative)
{
	return MODELSET_STRICMP(relative, "models\\gta3.img") == 0 ||
		MODELSET_STRICMP(relative, "models/gta3.img") == 0 ||
		MODELSET_STRICMP(relative, "models\\gta3.dir") == 0 ||
		MODELSET_STRICMP(relative, "models/gta3.dir") == 0;
}

void LoadPackIdentity(eModelSet set)
{
	gOriginalXboxProfiles[set] = false;
	char path[1024], line[256];
	BuildOverlayPath(set, "BUILD_INFO.txt", path, sizeof(path));
	FILE *file = fopen(path, "rt");
	if(!file) return;
	while(fgets(line, sizeof(line), file)){
		line[strcspn(line, "\r\n")] = '\0';
		if(strcmp(line, "Source=ORIGINAL_XBOX_US_1_0") == 0)
			gOriginalXboxProfiles[set] = true;
	}
	fclose(file);
}

void LoadAudioInventory()
{
	gOriginalXboxAudioAvailable = false;
	char path[1024], line[256] = {};
	BuildOverlayPath(MODEL_SET_MODERN, "audio/READY.txt", path, sizeof(path));
	FILE *file = fopen(path, "rt");
	if(!file) return;
	bool valid = fgets(line, sizeof(line), file) != nil;
	line[strcspn(line, "\r\n")] = '\0';
	valid = valid && strcmp(line, "ORIGINAL_XBOX_AUDIO_1") == 0;
	int count = 0;
	while(valid && fgets(line, sizeof(line), file)){
		line[strcspn(line, "\r\n")] = '\0';
		// The inventory is generated by the importer; paths remain inside audio.
		if(strncmp(line, "audio/", 6) != 0 || !line[6] ||
		   strpbrk(line + 6, "/\\:") || strstr(line, "..")){
			valid = false; break;
		}
		BuildOverlayPath(MODEL_SET_MODERN, line, path, sizeof(path));
		valid = FileExists(path);
		++count;
	}
	fclose(file);
	// 186 speech/ambience WAVs, nine stations, and the RAW/SDT bank pair.
	gOriginalXboxAudioAvailable = valid && count == 197;
}

void LoadVegetationManifest(eModelSet set)
{
	gNumVegetationModels[set] = 0;
	gVegetationManifestAvailable[set] = false;
	char path[1024];
	BuildOverlayPath(set, "vegetation_models.txt", path, sizeof(path));
	FILE *file = fopen(path, "rt");
	if(!file){
		debug("Model set: no vegetation manifest at %s; vegetation cannot be separated from world assets\n", path);
		return;
	}

	char line[256];
	while(gNumVegetationModels[set] < MAX_VEGETATION_MODELS &&
	      fgets(line, sizeof(line), file)){
		char *begin = line;
		while(*begin == ' ' || *begin == '\t')
			begin++;
		char *end = begin + strlen(begin);
		while(end > begin && (end[-1] == '\r' || end[-1] == '\n' ||
		      end[-1] == ' ' || end[-1] == '\t'))
			*--end = '\0';
		if(begin[0] == '\0' || begin[0] == '#' || begin[0] == ';')
			continue;
		char *extension = strrchr(begin, '.');
		if(extension && MODELSET_STRICMP(extension, ".dff") == 0)
			*extension = '\0';
		strncpy(gVegetationModels[set][gNumVegetationModels[set]], begin,
			MAX_MANIFEST_MODEL_NAME-1);
		gVegetationModels[set][gNumVegetationModels[set]][MAX_MANIFEST_MODEL_NAME-1] = '\0';
		gNumVegetationModels[set]++;
	}
	fclose(file);
	gVegetationManifestAvailable[set] = gNumVegetationModels[set] > 0;
	debug("Model set: loaded %d vegetation model names\n",
		gNumVegetationModels[set]);
}
}

void InitializeStartup(const char *gameRoot)
{
    if(gInitialized) return;
    NormalizeRoot(gameRoot);
    FindSettingsPath();
    gPcAvailable = assetvariants::Complete(gGameRoot,0) || assetvariants::LegacyPc(gGameRoot);
    gModernArchivePairAvailable = assetvariants::Complete(gGameRoot,1);
    const int selected = assetvariants::Select(gGameRoot);
    gActiveModelSet = gRequestedModelSet = selected == 1 ? MODEL_SET_MODERN : MODEL_SET_CLASSIC;
    gContentRoot = selected < 0 ? "" : assetvariants::ContentRoot(gGameRoot,selected);
#ifdef LCVR_PC_TRI_PACK
    if(selected == 0 && !gContentRoot.empty()) {
        auto package = std::filesystem::u8path(gGameRoot) / PcTriPack::Directory;
        gTriPackAvailable = PcTriPack::Validate(package, std::filesystem::u8path(gContentRoot), &gTriPackBatch);
        std::error_code defaultsError;
        const int installDefault = gTriPackAvailable && gTriPackBatch >= 16 &&
            std::filesystem::is_regular_file(package / ".install-defaults", defaultsError) ? 1 : 0;
        gTriPackRequested = GetPrivateProfileIntA("VR", "TriPackVehicles", installDefault, gSettingsPath) != 0;
        gTriPackActive = gTriPackAvailable && gTriPackRequested;
        gTriPackPoliceBetaRequested = GetPrivateProfileIntA("VR", "TriPackPoliceBeta", 0, gSettingsPath) != 0;
        gTriPackPoliceBetaActive = gTriPackActive && gTriPackBatch >= 10 && gTriPackPoliceBetaRequested;
        gTriPackHudRequested = GetPrivateProfileIntA("VR", "TriPackHudRadar", installDefault, gSettingsPath) != 0;
        gTriPackHudActive = gTriPackAvailable && gTriPackBatch >= 11 && gTriPackHudRequested;
        gTriPackFontsRequested = GetPrivateProfileIntA("VR", "TriPackFonts", installDefault, gSettingsPath) != 0;
        gTriPackFontsActive = gTriPackAvailable && gTriPackBatch >= 14 && gTriPackFontsRequested;
        gTriPackParticlesRequested = GetPrivateProfileIntA("VR", "TriPackParticles", installDefault, gSettingsPath) != 0;
        gTriPackParticlesActive = gTriPackAvailable && gTriPackBatch >= 15 && gTriPackParticlesRequested;
        gTriPackClaudeRequested = GetPrivateProfileIntA("VR", "TriPackClaude", installDefault, gSettingsPath) != 0;
        gTriPackClaudeActive = gTriPackAvailable && gTriPackBatch >= 16 && gTriPackClaudeRequested;
        gTriPackWeaponsRequested = GetPrivateProfileIntA("VR", "TriPackWeapons", installDefault, gSettingsPath) != 0;
        gTriPackWeaponsActive = gTriPackAvailable && gTriPackBatch >= 12 && gTriPackWeaponsRequested;
        if (gTriPackAvailable)
            gTriPackRoot = package.generic_u8string();
        if (gTriPackActive)
            gTriPackArchive = (package / PcTriPack::Archive).generic_u8string();
        if (gTriPackHudActive)
            gTriPackRadarArchive = (package / PcTriPack::RadarArchive).generic_u8string();
        if (gTriPackClaudeActive)
            gTriPackClaudeArchive = (package / PcTriPack::ClaudeArchive).generic_u8string();
        if (gTriPackAvailable && gTriPackBatch >= 13) {
            for (int i = 0; i < TRI_PACK_VEHICLE_OPTION_COUNT; ++i) {
                const unsigned value = GetPrivateProfileIntA("VR", TriPackVehicleKeys[i], 0, gSettingsPath);
                if (value < (unsigned)TriPackVehicleChoices[i]) gTriPackVehicleRequested[i] = value;
                if (gTriPackActive) gTriPackVehicleActive[i] = gTriPackVehicleRequested[i];
            }
            const int patriot = gTriPackVehicleActive[TRI_PACK_PATRIOT_LIVERY];
            const int cuban = gTriPackVehicleActive[TRI_PACK_CUBAN_LIVERY];
            if (patriot) gTriPackLiveryArchives[0] = (package / PcTriPack::LiveryArchives[patriot - 1]).generic_u8string();
            if (cuban) gTriPackLiveryArchives[1] = (package / PcTriPack::LiveryArchives[5]).generic_u8string();
        }
        if(gTriPackRequested)
            ALOG("Tri-Pack III vehicles and wheels: %s", gTriPackActive ? "active" : "local package unavailable or invalid");
        if (gTriPackHudRequested)
            ALOG("Tri-Pack III HUD and radar: %s", gTriPackHudActive ? "active" : "local package unavailable or invalid");
        if (gTriPackFontsRequested)
            ALOG("Tri-Pack III fonts: %s", gTriPackFontsActive ? "active" : "local package unavailable or invalid");
        if (gTriPackParticlesRequested)
            ALOG("Tri-Pack III particles: %s", gTriPackParticlesActive ? "active" : "local package unavailable or invalid");
        if (gTriPackClaudeRequested)
            ALOG("Tri-Pack III Claude: %s", gTriPackClaudeActive ? "active" : "local package unavailable or invalid");
        if (gTriPackWeaponsRequested)
            ALOG("Tri-Pack III weapons: %s", gTriPackWeaponsActive ? "active" : "local package unavailable or invalid");
    }
#endif
#ifdef __ANDROID__
    gAstcRequested = GetPrivateProfileIntA("VR", "AstcTextures", 1, gSettingsPath) != 0;
    for(int variant = 0; variant < 2; variant++){
        const auto root = assetvariants::ContentRoot(gGameRoot, variant);
        gAstcCacheAvailable[variant] = !root.empty() &&
            FileExists((root + "/" + QuestAstcCache::FileName).c_str());
    }
    if(selected >= 0 && gAstcRequested && gAstcCacheAvailable[selected]){
        gAstcConfigured = gAstcCache.Open(gContentRoot + "/" + QuestAstcCache::FileName);
        gAstcCacheAvailable[selected] = gAstcConfigured;
        if(gAstcConfigured)
            rw::d3d8::setNativeTextureCacheLookup(LoadAstcTexture);
        else
            ALOG("Invalid ASTC texture cache; using original textures.");
    }
#elif defined(RW_VULKAN)
    const bool bc7Requested = GetPrivateProfileIntA("VR", "Bc7Textures", 1, gSettingsPath) != 0;
    if(selected >= 0 && bc7Requested && !gContentRoot.empty()){
        const std::string bc7Path = gContentRoot + "/" + QuestBc7Cache::FileName;
        if(FileExists(bc7Path.c_str())){
            gBc7Configured = gBc7Cache.Open(bc7Path);
            if(gBc7Configured)
                rw::d3d8::setNativeTextureCacheLookup(LoadBc7Texture);
            else
                ALOG("Invalid PCVR BC7 texture cache; using original textures.");
        }
    }
#endif
    VrModLoader::Global().Initialize(gGameRoot);
    if(!VrModLoader::Global().Mods().empty()){
        ALOG("VrModLoader: %zu mod(s) active (saveTag='%s')",
            VrModLoader::Global().Mods().size(),
            VrModLoader::Global().ActiveSaveTag().c_str());
    }
    gOriginalXboxProfiles[MODEL_SET_MODERN] = gModernArchivePairAvailable;
    gXboxAvailable = false;
    if(gModernArchivePairAvailable) {
        LoadAudioInventory();
        char path[1024]; BuildOverlayPath(MODEL_SET_MODERN,"data/particle.cfg",path,sizeof(path));
        gXboxParticlesAvailable = FileExists(path);
        LoadVegetationManifest(MODEL_SET_MODERN);
    }
    gInitialized = true;
    ALOG("Complete asset variant selected: %s", selected < 0 ? "none" : GetSourceName(gActiveModelSet));
}
const char *ContentRoot() { return gContentRoot.c_str(); }
eModelSet GetActive() { return gActiveModelSet; }
eModelSet GetRequested() { return gRequestedModelSet; }

void SetRequested(eModelSet modelSet)
{
	if(!IsAvailable(modelSet))
		return;
	gRequestedModelSet = modelSet;
	char value[16];
	sprintf(value, "%d", (int)modelSet);
	WritePrivateProfileStringA("VR", "ModelSet", value, gSettingsPath);
}

void CycleRequested(int direction)
{
	if(direction == 0)
		return;
	int requested = gRequestedModelSet;
	for(int i = 0; i < MODEL_SET_COUNT; i++){
		requested = (requested+MODEL_SET_COUNT+(direction > 0 ? 1 : -1)) % MODEL_SET_COUNT;
		if(IsAvailable((eModelSet)requested)){
			SetRequested((eModelSet)requested);
			return;
		}
	}
}

bool IsModernActive()
{
	return gActiveModelSet == MODEL_SET_MODERN && gModernArchivePairAvailable;
}

bool IsXboxActive() { return false; }

bool IsOriginalXboxAudioActive() { return IsModernActive() && gOriginalXboxAudioAvailable; }
bool UseXboxParticles() { return IsModernActive() && gXboxParticlesAvailable; }

bool GetOriginalXboxAudioPath(const char *originalPath, char *resolvedPath, size_t size)
{
	if(!gInitialized || !IsOriginalXboxAudioActive() || !originalPath || !resolvedPath || size == 0)
		return false;
	const char *relative = originalPath;
	while(relative[0] == '.' && (relative[1] == '/' || relative[1] == '\\')) relative += 2;
	if(MODELSET_STRNICMP(relative, "audio/", 6) != 0 && MODELSET_STRNICMP(relative, "audio\\", 6) != 0)
		return false;
	if(!relative[6] || strpbrk(relative + 6, "/\\:") || strstr(relative, "..")) return false;
	char converted[256];
	const char *extension = strrchr(relative, '.');
	if(!extension) return false;
	if(MODELSET_STRICMP(extension, ".raw") == 0 || MODELSET_STRICMP(extension, ".sdt") == 0)
		snprintf(converted, sizeof(converted), "%s", relative);
	else {
		if(MODELSET_STRICMP(extension, ".wav") != 0 && MODELSET_STRICMP(extension, ".mp3") != 0) return false;
		if(size_t(extension - relative) + 6 > sizeof(converted)) return false;
		snprintf(converted, sizeof(converted), "%.*s.flac", int(extension - relative), relative);
	}
	// The importer writes lowercase filenames; engine audio tables use mixed
	// case (including sfx.RAW/SDT). Normalize only the relative audio path.
	for(char *p=converted;*p;++p){
		if(*p>='A' && *p<='Z') *p += 'a'-'A';
		if(*p=='\\') *p='/';
	}
	BuildOverlayPath(MODEL_SET_MODERN, converted, resolvedPath, size);
	return FileExists(resolvedPath);
}

bool IsRestartRequired() { return gRequestedModelSet != gActiveModelSet; }

#ifdef __ANDROID__
bool IsAstcTextureAvailable()
{
	return gAstcCacheAvailable[gRequestedModelSet] && rw::vulkan::deviceSupportsAstc6x6();
}

bool IsAstcTextureRequested() { return gAstcRequested && IsAstcTextureAvailable(); }
bool IsAstcTextureActive() { return gAstcConfigured && rw::vulkan::deviceSupportsAstc6x6(); }
bool IsTextureRestartRequired() { return IsAstcTextureRequested() != IsAstcTextureActive(); }

void ToggleAstcTextures()
{
	if(!IsAstcTextureAvailable())
		return;
	gAstcRequested = !gAstcRequested;
	WritePrivateProfileStringA("VR", "AstcTextures", gAstcRequested ? "1" : "0", gSettingsPath);
}
#endif

bool IsAvailable(eModelSet modelSet)
{
	return (modelSet == MODEL_SET_CLASSIC && gPcAvailable) ||
		(modelSet == MODEL_SET_MODERN && gModernArchivePairAvailable);
}

const char *GetName(eModelSet modelSet)
{
	return modelSet == MODEL_SET_CLASSIC ? "PC" : "ORIGINAL XBOX";
}

const char *GetSourceName(eModelSet modelSet)
{
	return modelSet == MODEL_SET_CLASSIC ? "PC" : "ORIGINAL XBOX";
}

eModelSet GetActiveForCategory(eModelCategory category)
{
	return category >= 0 && category < MODEL_CATEGORY_COUNT ? gActiveModelSet : MODEL_SET_CLASSIC;
}

eModelSet GetCalibrationSetForCategory(eModelCategory category)
{
	const eModelSet set = GetActiveForCategory(category);
	return gOriginalXboxProfiles[set] ? MODEL_SET_XBOX : set;
}

int GetVehiclePlacementSet(int model)
{
#ifdef LCVR_PC_TRI_PACK
    if(IsTriPackActive()) {
        switch(model) {
        case 101: case 102: case 111: case 119:
            return VehiclePlacement::TriPackSet;
        case 95: case 96: case 110: case 116:
            if(gTriPackBatch >= 2) return VehiclePlacement::TriPackSet;
            break;
        case 92: case 100: case 105: case 128:
            if(gTriPackBatch >= 3) return VehiclePlacement::TriPackSet;
            break;
        case 90: case 99: case 107: case 108: case 112: case 130: case 134: case 136:
            if(gTriPackBatch >= 4) return VehiclePlacement::TriPackSet;
            break;
        case 91: case 94: case 103: case 113: case 129: case 137:
            if(gTriPackBatch >= 5) return VehiclePlacement::TriPackSet;
            break;
        case 104: case 109: case 118: case 135:
            if(gTriPackBatch >= 6) return VehiclePlacement::TriPackSet;
            break;
        case 106: case 117: case 132: case 133: case 138: case 139: case 148: case 149:
            if(gTriPackBatch >= 7) return VehiclePlacement::TriPackSet;
            break;
        case 93: case 97: case 98: case 115: case 123: case 144: case 145: case 146:
            if(gTriPackBatch >= 8) return VehiclePlacement::TriPackSet;
            break;
        case 114: case 121: case 127:
            if(gTriPackBatch >= 9) return VehiclePlacement::TriPackSet;
            break;
        case 151: case 152: case 153: case 156: case 157:
            if(gTriPackBatch >= 10) return VehiclePlacement::TriPackSet;
            break;
        }
    }
#else
    (void)model;
#endif
    return GetCalibrationSetForCategory(MODEL_CATEGORY_VEHICLES);
}

eModelSet GetRequestedForCategory(eModelCategory category)
{
	return category >= 0 && category < MODEL_CATEGORY_COUNT ? gRequestedModelSet : MODEL_SET_CLASSIC;
}

void SetRequestedForCategory(eModelCategory category, eModelSet modelSet)
{
	if(category >= 0 && category < MODEL_CATEGORY_COUNT)
		SetRequested(modelSet == MODEL_SET_XBOX ? MODEL_SET_MODERN : modelSet);
}

void CycleRequestedCategory(eModelCategory category, int direction)
{
	if(category >= 0 && category < MODEL_CATEGORY_COUNT) CycleRequested(direction);
}

bool IsCategoryModernActive(eModelCategory category)
{
	return GetActiveForCategory(category) == MODEL_SET_MODERN;
}
bool IsCategoryModernRequested(eModelCategory category)
{
	return GetRequestedForCategory(category) == MODEL_SET_MODERN;
}
bool IsCategoryRestartRequired(eModelCategory category)
{
	return category >= 0 && category < MODEL_CATEGORY_COUNT && IsRestartRequired();
}
bool IsCategoryAvailable(eModelCategory category)
{
	return category >= 0 && category < MODEL_CATEGORY_COUNT && gModernArchivePairAvailable;
}

const char *GetCategoryName(eModelCategory category)
{
	if(category < 0 || category >= MODEL_CATEGORY_COUNT)
		return "UNKNOWN";
	return gCategoryNames[category];
}

bool HasVegetationManifest()
{
	return gVegetationManifestAvailable[MODEL_SET_MODERN] || gVegetationManifestAvailable[MODEL_SET_XBOX];
}

bool IsVegetationModel(const char *modelName)
{
	if(!modelName) return false;
	for(int set = MODEL_SET_MODERN; set < MODEL_SET_COUNT; set++)
		for(int i = 0; i < gNumVegetationModels[set]; i++)
			if(MODELSET_STRICMP(modelName, gVegetationModels[set][i]) == 0)
				return true;
	return false;
}

bool GetModernAssetPath(const char *relativePath, char *resolvedPath,
	size_t resolvedPathSize)
{
	// A complete variant is image zero, never an additional overlay archive.
	if(relativePath && IsGta3ArchivePath(relativePath)) return false;
	if(!relativePath || !resolvedPath || resolvedPathSize == 0 ||
	   !gModernArchivePairAvailable)
		return false;
	BuildOverlayPath(MODEL_SET_MODERN, relativePath, resolvedPath, resolvedPathSize);
	return FileExists(resolvedPath);
}

bool GetXboxAssetPath(const char *, char *, size_t) { return false; }

static bool IsOverlayPath(eModelSet modelSet, const char *path)
{
	if(!path || !gInitialized)
		return false;
	char overlayRoot[1024];
	BuildOverlayPath(modelSet, "", overlayRoot, sizeof(overlayRoot));
	return MODELSET_STRNICMP(path, overlayRoot, strlen(overlayRoot)) == 0;
}
bool IsModernAssetPath(const char *path) { return IsOverlayPath(MODEL_SET_MODERN, path); }
bool IsXboxAssetPath(const char *) { return false; }

bool IsTriPackAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackAvailable && gRequestedModelSet == MODEL_SET_CLASSIC;
#else
    return false;
#endif
}

bool IsTriPackActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackActive;
#else
    return false;
#endif
}

bool IsTriPackRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackRequested;
#else
    return false;
#endif
}

bool SetTriPackRequested(bool enabled)
{
#ifdef LCVR_PC_TRI_PACK
    if(!IsTriPackAvailable() ||
       !WritePrivateProfileStringA("VR", "TriPackVehicles", enabled ? "1" : "0", gSettingsPath))
        return false;
    gTriPackRequested = enabled;
    return true;
#else
    (void)enabled;
    return false;
#endif
}

const char *TriPackArchivePath()
{
#ifdef LCVR_PC_TRI_PACK
    if(gTriPackActive) return gTriPackArchive.c_str();
#endif
    return nullptr;
}

const char *TriPackRadarArchivePath()
{
#ifdef LCVR_PC_TRI_PACK
    if (gTriPackHudActive) return gTriPackRadarArchive.c_str();
#endif
    return nullptr;
}

bool IsTriPackVehicleOptionsAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 13;
#else
    return false;
#endif
}

int GetTriPackVehicleOption(eTriPackVehicleOption option, bool active)
{
#ifdef LCVR_PC_TRI_PACK
    return active ? gTriPackVehicleActive[option] : gTriPackVehicleRequested[option];
#else
    (void)option;
    (void)active;
    return 0;
#endif
}

bool CycleTriPackVehicleOption(eTriPackVehicleOption option, int direction)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackVehicleOptionsAvailable()) return false;
    const int count = TriPackVehicleChoices[option];
    const int value = (gTriPackVehicleRequested[option] + count + (direction < 0 ? -1 : 1)) % count;
    char text[16];
    snprintf(text, sizeof(text), "%d", value);
    if (!WritePrivateProfileStringA("VR", TriPackVehicleKeys[option], text, gSettingsPath)) return false;
    gTriPackVehicleRequested[option] = value;
    return true;
#else
    (void)option;
    (void)direction;
    return false;
#endif
}

const char *TriPackLiveryArchivePath(eTriPackVehicleOption option)
{
#ifdef LCVR_PC_TRI_PACK
    if (option == TRI_PACK_PATRIOT_LIVERY || option == TRI_PACK_CUBAN_LIVERY) {
        const auto &path = gTriPackLiveryArchives[option];
        if (!path.empty()) return path.c_str();
    }
#else
    (void)option;
#endif
    return nullptr;
}

bool IsTriPackHudAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 11;
#else
    return false;
#endif
}

bool IsTriPackHudRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackHudRequested;
#else
    return false;
#endif
}

bool IsTriPackHudActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackHudActive;
#else
    return false;
#endif
}

bool SetTriPackHudRequested(bool enabled)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackHudAvailable() ||
        !WritePrivateProfileStringA("VR", "TriPackHudRadar", enabled ? "1" : "0", gSettingsPath))
        return false;
    gTriPackHudRequested = enabled;
    return true;
#else
    (void)enabled;
    return false;
#endif
}

bool IsTriPackPoliceAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 10;
#else
    return false;
#endif
}

bool IsTriPackFontsAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 14;
#else
    return false;
#endif
}

bool IsTriPackFontsRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackFontsRequested;
#else
    return false;
#endif
}

bool IsTriPackFontsActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackFontsActive;
#else
    return false;
#endif
}

bool SetTriPackFontsRequested(bool enabled)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackFontsAvailable() ||
        !WritePrivateProfileStringA("VR", "TriPackFonts", enabled ? "1" : "0", gSettingsPath))
        return false;
    gTriPackFontsRequested = enabled;
    return true;
#else
    (void)enabled;
    return false;
#endif
}

bool IsTriPackWeaponsAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 12;
#else
    return false;
#endif
}

bool IsTriPackParticlesAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 15;
#else
    return false;
#endif
}

bool IsTriPackParticlesRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackParticlesRequested;
#else
    return false;
#endif
}

bool IsTriPackParticlesActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackParticlesActive;
#else
    return false;
#endif
}

bool SetTriPackParticlesRequested(bool enabled)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackParticlesAvailable() ||
        !WritePrivateProfileStringA("VR", "TriPackParticles", enabled ? "1" : "0", gSettingsPath))
        return false;
    gTriPackParticlesRequested = enabled;
    return true;
#else
    (void)enabled;
    return false;
#endif
}

bool IsTriPackWeaponsRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackWeaponsRequested;
#else
    return false;
#endif
}

bool IsTriPackClaudeAvailable()
{
#ifdef LCVR_PC_TRI_PACK
    return IsTriPackAvailable() && gTriPackBatch >= 16;
#else
    return false;
#endif
}

bool IsTriPackClaudeRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackClaudeRequested;
#else
    return false;
#endif
}

bool IsTriPackClaudeActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackClaudeActive;
#else
    return false;
#endif
}

bool SetTriPackClaudeRequested(bool enabled)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackClaudeAvailable() ||
        !WritePrivateProfileStringA("VR", "TriPackClaude", enabled ? "1" : "0", gSettingsPath))
        return false;
    gTriPackClaudeRequested = enabled;
    return true;
#else
    (void)enabled;
    return false;
#endif
}

const char *TriPackClaudeArchivePath()
{
#ifdef LCVR_PC_TRI_PACK
    if (gTriPackClaudeActive) return gTriPackClaudeArchive.c_str();
#endif
    return nullptr;
}

bool IsTriPackWeaponsActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackWeaponsActive;
#else
    return false;
#endif
}

bool SetTriPackWeaponsRequested(bool enabled)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackWeaponsAvailable() ||
        !WritePrivateProfileStringA("VR", "TriPackWeapons", enabled ? "1" : "0", gSettingsPath))
        return false;
    gTriPackWeaponsRequested = enabled;
    return true;
#else
    (void)enabled;
    return false;
#endif
}

bool IsTriPackPoliceBetaRequested()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackPoliceBetaRequested;
#else
    return false;
#endif
}

bool IsTriPackPoliceBetaActive()
{
#ifdef LCVR_PC_TRI_PACK
    return gTriPackPoliceBetaActive;
#else
    return false;
#endif
}

bool SetTriPackPoliceBetaRequested(bool beta)
{
#ifdef LCVR_PC_TRI_PACK
    if (!IsTriPackPoliceAvailable() ||
        !WritePrivateProfileStringA("VR", "TriPackPoliceBeta", beta ? "1" : "0", gSettingsPath))
        return false;
    gTriPackPoliceBetaRequested = beta;
    return true;
#else
    (void)beta;
    return false;
#endif
}

uint16_t *TriPackBonusVehicleName(const char *key)
{
#ifdef LCVR_PC_TRI_PACK
    if (key && gTriPackActive && gTriPackBatch >= 10) {
        struct Name {
            const char *key;
            uint16_t text[16] = {};
            Name(const char *tag, const char *display) : key(tag) {
                for (size_t i = 0; display[i] && i + 1 < sizeof(text) / sizeof(*text); ++i)
                    text[i] = static_cast<unsigned char>(display[i]);
            }
        };
        static Name names[] = {
            {"CUBAN", "Cuban Hermes"}, {"ZTYPE", "Z-Type"}, {"HERMES", "Hermes"},
            {"SABRE", "Sabre Turbo"}, {"DELUXO", "Deluxo"},
        };
        for (auto &name : names)
            if (strcmp(key, name.key) == 0) return name.text;
    }
#else
    (void)key;
#endif
    return nullptr;
}

int GetArchivePriority(const char *path)
{
#ifdef LCVR_UPSTATE_ENGINE
	if(QuestUpstate::IsAssetPath(path)) return 2;
#endif
	if(VrModLoader::Global().IsModAssetPath(path)) return 2;
#ifdef LCVR_PC_TRI_PACK
    if ((gTriPackActive || gTriPackHudActive || gTriPackClaudeActive) && path) {
        std::string normalized = path;
        for(char &c : normalized) if(c == '\\') c = '/';
        // Keep Upstate's expanded map tiles (radar00-radar27 in ul.img) above
        // Tri-Pack's base-city radar archive while still overriding gta3.img.
        if (gTriPackHudActive && MODELSET_STRICMP(normalized.c_str(), gTriPackRadarArchive.c_str()) == 0)
            return QuestUpstate::Active() ? 1 : 2;
        if ((gTriPackActive && MODELSET_STRICMP(normalized.c_str(), gTriPackArchive.c_str()) == 0) ||
            (gTriPackClaudeActive && MODELSET_STRICMP(normalized.c_str(), gTriPackClaudeArchive.c_str()) == 0))
            return 2;
        for (const auto &livery : gTriPackLiveryArchives)
            if (!livery.empty() && MODELSET_STRICMP(normalized.c_str(), livery.c_str()) == 0)
                return 2;
    }
#endif
	return IsModernAssetPath(path) || IsXboxAssetPath(path) ? 1 : 0;
}

const char *ResolveAssetPath(const char *originalPath, char *resolvedPath, size_t size)
{
#ifdef LCVR_UPSTATE_ENGINE
    const char *mod = QuestUpstate::Resolve(originalPath,resolvedPath,size);
    if(mod != originalPath) return mod;
#endif
    if(!gInitialized || !originalPath || !resolvedPath || !size || gContentRoot.empty()) return originalPath;
    std::string relative=originalPath;
    for(char &c:relative) if(c=='\\') c='/';
#ifdef LCVR_PC_TRI_PACK
    if (gTriPackPoliceBetaActive &&
        MODELSET_STRICMP(relative.c_str(), (gTriPackRoot + "/models/tripack.dir").c_str()) == 0) {
        snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),PcTriPack::BetaDirectory);
        return resolvedPath;
    }
#endif
    const auto first=relative.find_first_not_of(" \t\r\n");
    if(first==std::string::npos) return originalPath;
    relative=relative.substr(first,relative.find_last_not_of(" \t\r\n")-first+1);
    std::string root=gGameRoot; for(char &c:root) if(c=='\\') c='/';
    if(relative.compare(0,root.size(),root)==0) relative.erase(0,root.size());
    while(relative.compare(0,2,"./")==0) relative.erase(0,2);
    if(!assetvariants::Safe(relative)) return originalPath;
    if(VrModLoader::Global().ResolveLooseOverride(relative.c_str(), resolvedPath, size))
        return resolvedPath;
    std::string lower=relative; for(char &c:lower) if(c>='A'&&c<='Z') c+=32;
#ifdef LCVR_PC_TRI_PACK
    if (gTriPackHudActive && lower == PcTriPack::Hud) {
        snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),PcTriPack::Hud);
        return resolvedPath;
    }
    if (gTriPackFontsActive && lower == PcTriPack::Fonts) {
        snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),PcTriPack::Fonts);
        return resolvedPath;
    }
    if (gTriPackParticlesActive) {
        // The PC particle manager opens the config by basename from DATA.
        if (lower == "particle.cfg") lower = PcTriPack::ParticleConfig;
        if (lower == PcTriPack::ParticleConfig || lower == PcTriPack::ParticleTextures) {
            snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),lower.c_str());
            return resolvedPath;
        }
    }
    if (gTriPackWeaponsActive)
        for (const char *file : PcTriPack::WeaponFiles)
            if (lower == file) {
                snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),file);
                return resolvedPath;
            }
    if (gTriPackActive && gTriPackBatch >= 10) {
        // The stock loaders open the two DATA files by basename.
        if (lower == "carcols.dat") lower = "data/carcols.dat";
        if (gTriPackVehicleActive[TRI_PACK_VEHICLE_DATA]) {
            const char *tuned = nullptr;
            if (lower == "handling.cfg" || lower == "data/handling.cfg")
                tuned = PcTriPack::TunedHandling;
            else if (lower == "data/carcols.dat")
                tuned = gTriPackPoliceBetaActive ? PcTriPack::TunedBetaColors : PcTriPack::TunedColors;
            else if (lower == "models/coll/vehicles.col")
                tuned = PcTriPack::TunedCollisions;
            if (tuned) {
                snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),tuned);
                return resolvedPath;
            }
        }
        for (const char *file : PcTriPack::ExpandedLooseFiles)
            if (lower == file) {
                const char *selected = gTriPackPoliceBetaActive && lower == "data/carcols.dat" ?
                    PcTriPack::BetaColors : file;
                snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),selected);
                return resolvedPath;
            }
    }
    if(gTriPackActive)
        for(const char *file : PcTriPack::LooseFiles)
            if(lower == file) {
                snprintf(resolvedPath,size,"%s/%s",gTriPackRoot.c_str(),file);
                return resolvedPath;
            }
#endif
    if(lower.compare(0,6,"skins/")==0) {
        snprintf(resolvedPath,size,"%s%s",gGameRoot,relative.c_str());return resolvedPath;
    }
    if(lower == "models/menu_map_pcvr.txd" || lower == "models/menu_map_upstate_pcvr.txd" ||
       lower == "models/menu_map_quest.txd" || lower == "models/menu_map_upstate_quest.txd") {
        snprintf(resolvedPath,size,"%s/%s",gContentRoot.c_str(),relative.c_str());
        if(FILE *f = fopen(resolvedPath,"rb")) { fclose(f); return resolvedPath; }
        snprintf(resolvedPath,size,"%s%s",gGameRoot,relative.c_str());
        return resolvedPath;
    }
    // Only retail-content paths are redirected. Saves, INIs, captures and mods
    // retain the installation root; bare names use the active CFileMgr directory.
    bool content=false;
    for(const char *prefix:{"data/","models/","anim/","text/","audio/","txd/","neo/","movies/"})
        if(lower.compare(0,strlen(prefix),prefix)==0) content=true;
    if(!content) return originalPath;
    snprintf(resolvedPath,size,"%s/%s",gContentRoot.c_str(),relative.c_str());
    return resolvedPath;
}
}
