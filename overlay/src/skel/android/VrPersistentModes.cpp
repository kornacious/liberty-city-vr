#include "common.h"
#include "VrPersistentModes.h"
#include "VrSettingsStore.h"
#include "platform_android.h"
#include "WorldSession.h"
#include "RuntimeLog.h"
#include "IniFile.h"

#include <stdio.h>
#include <string.h>

template<typename T>
static inline T clamp(T val, T low, T high) {
	return val < low ? low : (val > high ? high : val);
}

namespace androidgame {

bool gBodyIKSettingsLoaded = false;
bool gCutsceneModeSettingsLoaded = false;
int gCutsceneMode = 1;
int gBodyIKEnabled = 1;
int gVehicleBodyIKEnabled = 1;
int gHandTrackingInput = 0;
static bool
GetBodyIKSettingsPath(char *out, size_t outSize)
{
	if(out == nil || outSize == 0)
		return false;

	const char *root = WorldSession::IsViewer() ? platform::storageRoot() : platform::configurationRoot();
	if(root == nil || root[0] == '\0')
		return false;

	const int written =
		snprintf(out, outSize, "%s/vr_body_ik.cfg", root);
	return written > 0 && (size_t)written < outSize;
}

static bool
GetCutsceneModeSettingsPath(char *out, size_t outSize)
{
	if(out == nil || outSize == 0)
		return false;

	const char *root = WorldSession::IsViewer() ? platform::storageRoot() : platform::configurationRoot();
	if(root == nil || root[0] == '\0')
		return false;

	const int written =
		snprintf(out, outSize, "%s/vr_cutscene_mode.cfg", root);
	return written > 0 && (size_t)written < outSize;
}

// Read the legacy INI through an absolute path once, when migrating an
// existing preference to the Android-native persistent setting file.
static int
ReadLegacyCutsceneMode(int fallback)
{
	char iniPath[512];
	const char *root = WorldSession::IsViewer() ? platform::storageRoot() : platform::configurationRoot();
	if(root == nil || root[0] == '\0')
		return clamp(fallback, 0, 1);

	const int written =
		snprintf(iniPath, sizeof(iniPath), "%s/vr_settings.ini", root);
	if(written <= 0 || (size_t)written >= sizeof(iniPath))
		return clamp(fallback, 0, 1);

	return clamp((int)(int32)GetPrivateProfileIntA("VR", "CutsceneMode",
		fallback, iniPath), 0, 1);
}

static bool
WritePersistentCutsceneModeSettings(const char *path, int mode)
{
	char buf[64];
	const int clamped = clamp(mode, 0, 1);
	snprintf(buf, sizeof(buf), "CutsceneMode=%d\n", clamped);
	if(!VrSettingsStore::AtomicWriteTextFile(path, buf)){
		__android_log_print(ANDROID_LOG_ERROR, "LibertyVR",
			"[CutsceneModeSettings] cannot atomically write %s", path);
		return false;
	}
	if(VrSettingsStore::Global().IsInitialized())
		VrSettingsStore::Global().SetInt("CutsceneMode", "CutsceneMode", clamped);
	return true;
}

void
LoadPersistentCutsceneModeSettings(void)
{
	if(gCutsceneModeSettingsLoaded)
		return;

	char path[512];
	if(!GetCutsceneModeSettingsPath(path, sizeof(path)))
		return; // game-data root may not be ready yet; retry on later access

	FILE *f = fopen(path, "rb");
	if(f == nil){
		// First launch with this implementation: preserve any existing
		// CutsceneMode from vr_settings.ini before creating the native file.
		const int mode = ReadLegacyCutsceneMode(gCutsceneMode);
		if(!WritePersistentCutsceneModeSettings(path, mode))
			return;
		gCutsceneMode = mode;
		gCutsceneModeSettingsLoaded = true;
		__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
			"[CutsceneModeSettings] migrated/created %s CutsceneMode=%d",
			path, gCutsceneMode);
		return;
	}

	int mode = gCutsceneMode;
	bool modeSeen = false;
	char line[128];
	while(fgets(line, sizeof(line), f) != nil){
		int value = 0;
		if(sscanf(line, "CutsceneMode=%d", &value) == 1){
			mode = clamp(value, 0, 1);
			modeSeen = true;
		}
	}
	fclose(f);

	if(!modeSeen){
		// Recover a malformed or empty file from the legacy INI if possible.
		mode = ReadLegacyCutsceneMode(gCutsceneMode);
		if(!WritePersistentCutsceneModeSettings(path, mode))
			return;
	}

	gCutsceneMode = mode;
	gCutsceneModeSettingsLoaded = true;
	__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
		"[CutsceneModeSettings] loaded %s CutsceneMode=%d",
		path, gCutsceneMode);
}

void
SavePersistentCutsceneModeSettings(void)
{
	char path[512];
	if(!GetCutsceneModeSettingsPath(path, sizeof(path))){
		__android_log_print(ANDROID_LOG_ERROR, "LibertyVR",
			"[CutsceneModeSettings] save skipped: gameDataRoot unavailable");
		return;
	}

	if(!WritePersistentCutsceneModeSettings(path, gCutsceneMode))
		return;

	gCutsceneModeSettingsLoaded = true;
	__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
		"[CutsceneModeSettings] saved %s CutsceneMode=%d",
		path, gCutsceneMode);
}

void
LoadPersistentBodyIKSettings(void)
{
	if(gBodyIKSettingsLoaded)
		return;

	char path[512];
	if(!GetBodyIKSettingsPath(path, sizeof(path)))
		return; // storage root not ready; retry later

	FILE *f = fopen(path, "rb");
	if(f == nil){
		// First run / no IK settings yet. Create the file immediately so
		// persistence has one deterministic Android-native location.
		f = fopen(path, "wb");
		if(f == nil){
			__android_log_print(ANDROID_LOG_ERROR, "LibertyVR",
				"[BodyIKSettings] cannot create %s", path);
			return;
		}
		fprintf(f, "BodyIK=1\nVehicleBodyIK=1\n");
		fflush(f);
		fclose(f);

		gBodyIKEnabled = 1;
		gVehicleBodyIKEnabled = 1;
		gBodyIKSettingsLoaded = true;
		__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
			"[BodyIKSettings] created defaults at %s", path);
		return;
	}

	int body = 1;
	int vehicle = 1;
	bool bodySeen = false;
	bool vehicleSeen = false;
	char line[128];

	while(fgets(line, sizeof(line), f) != nil){
		int value = 0;
		if(sscanf(line, "BodyIK=%d", &value) == 1){
			body = value != 0 ? 1 : 0;
			bodySeen = true;
		}else if(sscanf(line, "VehicleBodyIK=%d", &value) == 1){
			vehicle = value != 0 ? 1 : 0;
			vehicleSeen = true;
		}
	}
	fclose(f);

	if(bodySeen)
		gBodyIKEnabled = body;
	if(vehicleSeen)
		gVehicleBodyIKEnabled = vehicle;

	// A malformed/empty file should not silently become "loaded OFF forever".
	// Rewrite a canonical file from the values we actually accepted.
	if(!bodySeen || !vehicleSeen){
		FILE *rewrite = fopen(path, "wb");
		if(rewrite != nil){
			fprintf(rewrite, "BodyIK=%d\nVehicleBodyIK=%d\n",
				gBodyIKEnabled ? 1 : 0,
				gVehicleBodyIKEnabled ? 1 : 0);
			fflush(rewrite);
			fclose(rewrite);
		}
	}

	gBodyIKSettingsLoaded = true;
	__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
		"[BodyIKSettings] loaded %s BodyIK=%d VehicleBodyIK=%d",
		path, gBodyIKEnabled, gVehicleBodyIKEnabled);
}

void
SavePersistentBodyIKSettings(void)
{
	char path[512];
	if(!GetBodyIKSettingsPath(path, sizeof(path))){
		__android_log_print(ANDROID_LOG_ERROR, "LibertyVR",
			"[BodyIKSettings] save skipped: gameDataRoot unavailable");
		return;
	}

	char buf[96];
	snprintf(buf, sizeof(buf), "BodyIK=%d\nVehicleBodyIK=%d\n",
		gBodyIKEnabled ? 1 : 0,
		gVehicleBodyIKEnabled ? 1 : 0);
	if(!VrSettingsStore::AtomicWriteTextFile(path, buf)){
		__android_log_print(ANDROID_LOG_ERROR, "LibertyVR",
			"[BodyIKSettings] cannot atomically write %s", path);
		return;
	}
	if(VrSettingsStore::Global().IsInitialized()){
		VrSettingsStore::BatchGuard batch(VrSettingsStore::Global());
		VrSettingsStore::Global().SetInt("BodyIK", "BodyIK", gBodyIKEnabled ? 1 : 0);
		VrSettingsStore::Global().SetInt("BodyIK", "VehicleBodyIK", gVehicleBodyIKEnabled ? 1 : 0);
	}

	gBodyIKSettingsLoaded = true;
	__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
		"[BodyIKSettings] saved %s BodyIK=%d VehicleBodyIK=%d",
		path, gBodyIKEnabled, gVehicleBodyIKEnabled);
}

} // namespace androidgame
