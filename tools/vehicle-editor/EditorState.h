#pragma once

#include "Assets.h"
#include "FrameLimiter.h"
#include "History.h"
#include "Preferences.h"
#include "Process.h"
#include "Speedometer.h"
#include "VehicleMirrors.h"
#ifdef _WIN32
// Windows' obsolete memory-model macros collide with RenderWare math locals.
#undef near
#undef far
#endif
#include "DesktopMirror.h"
#include "imgui.h"
#include "ImGuizmo.h"
#include <chrono>
#include <future>
#include <rw.h>
#include <set>
#include "vulkan/rwvk.h"

using namespace VehiclePlacement;
using namespace editor;

// Shared editor state (defined in main.cpp)
extern rw::EngineOpenParams engineOpenParams;
extern rw::World *world;
extern rw::Camera *camera;
extern int nodeOffset;
extern rw::Clump *clump;
extern std::vector<rw::Clump *> wheelClumps;
extern std::vector<rw::TexDictionary *> dictionaries;
extern rw::TexDictionary *genericDictionaries[3];
extern std::string genericHashes[3];
extern Assets assets;
extern Legacy legacy, radioLegacy, radioDefaults;
extern Store store;
extern Pack *editing;
extern int layer, set, selected, element, operation;
extern int mirrorPick, mirrorPickModel, mirrorPickSet;
extern int transferTarget;
extern char pcvrData[1024], pcvrUser[1024];
extern bool importSharedTemplate;
extern Vec seat, eye;
extern bool cameraInitialized, autoResetCamera, vsync, invertX, invertY;
extern int fpsLimit;
extern bool speedometerAnalog, speedometerMetric;
extern float speedometerPreviewKmh;
extern fs::path preferencesPath;
extern std::string imguiSettingsPath, preferencesError, savedPreferences, observedPreferences;
extern bool preferencesWritable;
extern std::chrono::steady_clock::time_point preferencesChangedAt;
extern float panSensitivity, rotationSensitivity;
extern float background[3];
extern float yaw, pitch, fov, steering, eyeAboveSeat;
extern bool extras[6], dirty, showHud, showWheel, orbit, closeRequested;
extern char gamePath[1024], workPath[1024], search[128], adbPath[1024];
extern char managerPath[1024];
extern char importPath[1024];
extern std::string message, fingerprintNow;
extern std::string deviceOutput;
extern bool showDeviceOutput, effectivePreview, liveSync, taskIsLive;
extern std::string liveObserved, liveSent, liveStatus;
extern std::chrono::steady_clock::time_point liveChangedAt;
extern std::map<std::string, std::string> reviews;
extern std::set<std::string> staleReviews;
extern std::set<std::string> selection;
extern History history;
extern Values clipboard;
extern std::future<std::string> deviceTask;
extern int deviceIndex, conflictPreference;
extern int smokeFrames, smokeCount;
extern bool smokeOk;
extern bool modelTextures;
extern bool modelWheels;
extern bool smokeAll;
extern int smokeIndex, smokeFailures;
extern int viewportWidth, viewportHeight;
extern bool editorQuit;
extern float gizmoView[16], gizmoProj[16];
extern fs::path editorExecutableFolder;

// Preferences & workspace helpers (main.cpp)
fs::path resolveEditorPath(const char *path);
fs::path targetWorkspace(int target);
Preferences capturePreferences();
void applyPreferences(const Preferences &p);
void savePreferences(bool force = false);

// Model loading, reviews & workspace persistence (EditorModel.cpp)
const char *node(rw::Frame *f);
void *nodeCtor(void *o, rw::int32 off, rw::int32);
void *nodeCopy(void *d, void *s, rw::int32 off, rw::int32);
rw::Stream *nodeRead(rw::Stream *s, rw::int32 n, void *o, rw::int32 off, rw::int32);
Vec vec(rw::V3d v);
rw::V3d rwv(Vec v);
rw::Texture *textureFind(const char *name);
void clearModel();
rw::TexDictionary *loadTxd(std::vector<uint8_t> b);
rw::Clump *loadDff(std::vector<uint8_t> &b);
rw::Frame *findFrame(rw::Frame *f, const std::string &name);
Values values(bool gamePreview = false);
void remember();
std::string currentSection();
void setValue(const std::string &key, float value);
void driver();
void loadModel();
void checkReviews();
void readReviews();
bool saveReviews();
void openWorkspace();
bool save();

// 3D rendering, gizmo & mirror picking (EditorRender.cpp)
bool visible(rw::Atomic *a);
void renderModel();
bool mirrorParent(int mirror, Basis &parent);
VehicleMirrors::Fit mirrorFit(int mirror);
void renderMirrorPlacements(const Values &v);
void renderPlacement();
void gizmo();
void fitPickedMirror(int mirror, Vec origin, Vec direction);
void draw(float dt);
void drawUiOverlay();
void shutdownEditorRender();

// ImGui UI & device bridge commands (EditorUi.cpp)
std::string status(int s, const Vehicle &car);
void editField(const char *key, const char *label, Values &v);
void transformFields(const std::string &prefix, Values &v, bool size);
void device(const std::string &action, bool automatic = false);
void ui();
