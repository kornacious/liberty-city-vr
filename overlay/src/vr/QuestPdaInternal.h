#pragma once
#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestPda.h"
#include "QuestPdaLayout.h"
#include "QuestPdaUi.h"
#include "QuestPdaMesh.h"
#include "QuestPagerInbox.h"
#include "QuestRadio.h"
#include "QuestPortableAudio.h"
#include "QuestNativeSettings.h"
#include "QuestSettingsMenu.h"
#include "android.h"
#include "platform_android.h"
#include "OculusVR.h"
#include "Camera.h"
#include "Clock.h"
#include "main.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Pad.h"
#include "Pools.h"
#include "Script.h"
#include "Vehicle.h"
#include "Frontend.h"
#include "CutsceneMgr.h"
#include "DMAudio.h"
#include "GameRenderCommand.h"
#include "GenericGameStorage.h"
#include "PCSave.h"
#include "Messages.h"
#include "Stats.h"
#include "Radar.h"
#include "Text.h"
#include "TxdStore.h"
#include "FileMgr.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "VrHapticProfiles.h"
#include "Zones.h"
#include "World.h"
#include "vulkan/rwvk.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

extern bool gVrFirstPersonActive;
extern CVehicle *FindPlayerVehicle(void);


namespace QuestPda {
namespace detail {

using namespace QuestPdaLayout;
static_assert(static_cast<int>(QuestPdaLayout::PageControllerDiagram) == static_cast<int>(VR_MENU_PAGE_CONTROLLER_DIAGRAM),
              "PageControllerDiagram must match VR_MENU_PAGE_CONTROLLER_DIAGRAM");
static_assert(static_cast<int>(QuestPdaLayout::PagePerformance) == static_cast<int>(VR_MENU_PAGE_PERFORMANCE),
              "PagePerformance must match VR_MENU_PAGE_PERFORMANCE");
static_assert(static_cast<int>(QuestPdaLayout::PageDiagnostics) == static_cast<int>(VR_MENU_PAGE_DIAGNOSTICS),
              "PageDiagnostics must match VR_MENU_PAGE_DIAGNOSTICS");

struct Plane {
	CVector origin, right, up, normal;
	float width = DefaultWidth;
};

struct GrabState {
	bool active = false;
	bool resizing = false;
	bool viaRay = false;
	bool twoHandResize = false;
	int hand = -1;
	float rayDist = 0.0f;
	float startWidth = DefaultWidth;
	float startTwoHandDist = 0.0f;
	float localOffsetRight = 0.0f;
	float localOffsetUp = 0.0f;
	float localOffsetNormal = 0.0f;
};

enum ModalKind {
	ModalNone = 0,
	ModalNewGame = 1,
	ModalLoadSlot = 2,
	ModalDeleteSlot = 3,
	ModalDeleteInputProfile = 4,
	ModalSaveSlot = 5,
	ModalDeletePhoto = 6,
};

struct GameEntry {
	enum Action {
		ActionNone = 0,
		ActionNewGame = 1,
		ActionSpacer = 2,
		ActionLoadAutosave = 3,
		ActionLoadSlot = 4,
		ActionDeleteSlot = 5,
		ActionSaveSlot = 6,
		ActionSaveQuickSnapshot = 7,
		ActionLoadQuickSnapshot = 8,
		ActionDeleteQuickSnapshot = 9,
	};
	Action action = ActionNone;
	int slot = 0; // AUTOSAVE_SLOT (-1) or 0..7
	std::string label;
	std::string value;
	bool available = true;
};

constexpr float kPi = 3.14159265f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kPinnedMaxDistanceM = 15.0f;
constexpr float kHandheldWidthM = 0.24f;
constexpr float kHolsteredWidthM = 0.14f;
constexpr float kMapSpanPxAt1x = 350.0f;
constexpr float kMapWorldSize = 4000.0f;


extern bool gLoaded;
extern int gTheme;
extern bool gScreenAntiAliasing;
extern int gHolsterSlot;
extern bool gHolsterVisible;
extern int gHolsterGrabDist;
extern int gCamAspect;
extern AnchorConfig gAnchor;
extern Plane gPinnedPlane;
extern bool gHasPinnedPlane;
extern bool gNeedsRecenter;

struct HandheldCalib {
	int pdaXmm = 34;
	int pdaYmm = 135;
	int pdaZmm = -7;
	int pdaPitchDeg = 28;
	int pdaYawDeg = 14;
	int pdaRollDeg = 0;
	int holdHandPitchDeg = 0;
	int holdHandYawDeg = 0;
	int holdHandRollDeg = 0;
	int pointHandPitchDeg = 0;
	int pointHandYawDeg = 0;
	int pointHandRollDeg = 0;
	void Reset() { *this = HandheldCalib{}; }
};
extern HandheldCalib gCalib;

extern int gHeldHand;
extern bool gHeldGripLatched;

// LoveOS 3.1 Multi-App State
extern int gActiveApp;
extern int gHomeFocus;
extern bool gLockMode;

// Handheld last-screen persistence (holstered/handheld variant only)
extern int gHandheldSavedApp;
extern int gHandheldSavedSettingsPage;
extern int gHandheldSavedTopTab;
extern int gHandheldSavedSubTab;

// Deferred New Game / Load Game transition executed safely in androidgame::Step()
extern int gPendingTransitionKind;
extern int gPendingTransitionSlot;

// Settings state
extern int gActiveTopTab;
extern int gActiveSubTab;
extern int gScrollOffset;
extern int gLastPage;

// Game app state
extern int gGameTab;
extern int gGameScroll;
extern int gGameSelection;
extern bool gGameLastCanQuickSave;
extern std::vector<GameEntry> gGameEntries;

// Modal confirmation dialog
extern ModalKind gModal;
extern int gModalSlot;
extern int gModalFocus;

// Map app state
extern float gMapCenterX;
extern float gMapCenterY;
extern float gMapZoom;
extern bool gMapNeedsCenter;
extern bool gMapHasCenteredOnce;
extern bool gMapTracking;
extern bool gMapAutoRotate;
extern bool gMapMarkMode;
extern bool gMapSuppressDragUntilLift;
extern int gMapTxdSlot;
extern bool gMapTxdAttempted;
extern RwTexture *gMapTiles[9];

// Music app state
extern int gMusicTab;
extern int gMusicRadioSelection;
extern int gMusicMp3Scroll;
extern int gMusicMp3Selection;
extern double gLastVisUpload;

// Camera app state
extern float gCamZoom;
extern bool gCamFront;
extern float gCamFlash;
extern std::string gCamToast;
extern double gCamToastUntil;
extern bool gCamChordDown;
extern std::thread gCamSaveThread;
extern std::atomic<bool> gCamSaveDone;
extern std::string gCamSavedFilename;
extern bool gCamSavedSuccess;
extern bool gCamSaveResultPending;
extern bool gCamGalleryMode;
extern int gCamGalleryIndex;
extern std::vector<std::string> gCamGalleryFiles;
extern RwRaster *gCamGalleryRaster;
extern std::string gCamGalleryLoadedPath;

// Logs app state
extern int gLogsTab;
extern int gLogsScroll;
extern int gLogsSelection;
extern std::string gLogsHeader;
extern std::vector<QuestPdaUi::RowView> gLogsRows;

// Net (Multiplayer) app state
extern int gNetTab;
extern int gNetScroll;
extern int gNetSelection;
extern std::string gNetHeader;
extern std::vector<QuestPdaUi::RowView> gNetRows;

// Interaction & Collision State
extern bool gInteracting;
extern unsigned gInteractingHands;
extern unsigned gPointingHands;
extern bool gLaserBtnDown;
extern double gLaserBtnSince;
extern bool gConsumedOnFootA;
extern bool gTriggerDown[2];
extern bool gGripDown[2];
extern Touch gTouch[2];
extern bool gWasTouching[2];
extern bool gFingerApproachedFront[2];
extern GrabState gGrab;

// Laser drag tracking
extern HitTarget::Kind gLaserDragKind;
extern int gLaserDragHand;
extern float gLaserLastPx;
extern float gLaserLastPy;

// Lock-mode controller edge latches
extern bool gLockUnlockComboDown;
extern bool gLockADown;
extern bool gLockBDown;
extern bool gLockXDown;
extern bool gLockYDown;
extern bool gLockLtDown;
extern bool gLockRtDown;
extern double gLockNavRepeatAtX;
extern double gLockNavRepeatAtY;
extern int gLockNavDirX;
extern int gLockNavDirY;
extern double gLockLastNowMs;


extern HitTarget gHover;
extern bool gHasPointer;
extern float gPointerX;
extern float gPointerY;
extern bool gLaserActive;

extern char gNotice[96];

extern uint8_t gPixels[Width * Height * 4];
extern RwRaster *gRaster;
extern RwTexture *gTexture;
extern uint64_t gLastContentHash;
extern bool gTextureDirty;
extern double gLastUpdateTime;

// Core pose, settings, and state helpers (QuestPda.cpp)
void ResetLockNavState();
void SaveHandheldScreenState();
double Now();
std::string SettingsPath();
bool IsGripLockEnabled();
void LoadSettings();
void SaveSettings();
bool CanUseWorldVr();
bool CanShowWorldPda();
bool HandsUnavailableForPda();
bool GetBodyFrame(CVector &eyePos, CVector &bodyRight, CVector &bodyForward, CVector &bodyUp);
bool GetHandBasis(int hand, bool useGrip, CVector &originOut,
                  CVector &rightOut, CVector &upOut, CVector &forwardOut);
bool GetHandWorldPose(int hand, bool useGrip, CVector &originOut, CVector &forwardOut);
bool BuildHolsterPlane(Plane &p);
bool BuildHeldPlane(int hand, Plane &p);
void RecenterToHead();
bool BuildPlane(Plane &p);
bool IsBackRowLabel(const std::string &label);
void SyncTabsWithMenuPage();
void BuildRowViews(const QuestNativeSettings::Page &page,
                   std::vector<QuestPdaUi::RowView> &rowsOut,
                   std::vector<int> &sourceIndicesOut,
                   bool stepperFlags[RowsVisible]);
void StartMoveGrab(int hand, bool viaRay, float rayDist, const CVector &grabPoint, const Plane &plane);
void StartResizeGrab(int hand, bool viaRay, const Plane &plane);
void HandleBackAction();
void HandlePageCycle(int direction, int settingsTotalRows);
void ToggleLockMode();
void ApplyDragAction(HitTarget::Kind kind, float px, float py, float dx, float dy);
void ActivateHit(const HitTarget &hit, float hitPx, float hitPy, const std::vector<int> &sourceIndices, int settingsTotalRows);
HitContext BuildCurrentHitContext(int visibleRows, const bool *stepperFlags, bool controllerDiagram = false);

// App helpers (QuestPdaApps.cpp)
std::string WideToCleanAscii(const wchar *w, bool stripColorMarkers = true);
void RefreshGameEntries();
void RefreshLogsRows();
void RefreshNetRows();
void ActivateNetRow(int rowIndex);
bool CycleNetRow(int rowIndex, int direction);
void EnsureMapTextures();
void ReleaseMapTextures();
void RecenterMapOnPlayer();
bool HasMapWaypoint();
void ClearMapWaypoint();
void PlaceMapWaypoint(float wx, float wy);
void MapPixelToWorld(float px, float py, float &wxOut, float &wyOut);
float GetMapRotationRadians();
void StepMapZoom(int direction);
void ToggleMapTrackAction();
void ToggleMapAutoRotateAction();
void ToggleMapMarkAction();
void SwitchApp(int newApp);
void TriggerCameraCapture();
void PollCameraCapture();
void RefreshCameraGallery();
void StepCameraGallery(int delta);
void ReleaseCameraGalleryRaster();
RwRaster *GetCameraGalleryRaster();
void ExecuteModalOk();

// Rendering helpers (QuestPdaRender.cpp)
uint64_t HashState(const QuestPdaUi::RenderState &s);
bool EnsureTexture();
void UploadPixelsIfDirty(const QuestPdaUi::RenderState &state, bool forceAnim = false);
CVector PlanePoint(const Plane &p, float px, float py, float depth);
void DrawClippedPlaneQuad(const Plane &p, float x0, float y0, float x1, float y1,
                          float u0, float v0, float u1, float v1,
                          float depth, RwRGBA tint);
void RenderMapViewport(const Plane &p);
void PublishCameraFrame(const Plane &p);
void RenderCameraViewport(const Plane &p);
bool IsBezelButtonHighlighted(int role, float vx, float vy, const Palette &pal, Color &overrideOut);
void RenderBlenderCasing(const Plane &p, const Palette &pal, bool showResizeHighlight);
void RenderPoweredOffScreen(const Plane &p, const Palette &pal);
void RenderScreenQuad(const Plane &p, bool alphaBlend);

} // namespace detail
} // namespace QuestPda
#endif
