#pragma once

// Bridge between the Android/OpenXR application layer and the game.
//
// On Windows the skeleton owns main() and spins its own loop. Here the loop
// belongs to OpenXR: xrWaitFrame paces the application, and the game has to be
// stepped from inside a frame that has already begun. So the skeleton is
// reduced to init / step / shutdown and the app layer drives it.

#include <vulkan/vulkan.h>

class CControllerState;

namespace androidgame {

// The Vulkan objects the OpenXR session created. librw's Vulkan backend adopts
// these rather than opening a device of its own, so they have to reach
// rsRWINITIALIZE intact: RwEngineOpen forwards displayID straight into
// rw::EngineOpenParams on this platform.
struct VulkanContext
{
	VkInstance instance;
	VkPhysicalDevice physicalDevice;
	VkDevice device;
	bool fragmentStoresAndAtomicsEnabled;
	bool fragmentDensityMapEnabled;
	bool fragmentShadingRateEnabled;
	bool vrsLayered;
	unsigned int vrsTexelWidth;
	unsigned int vrsTexelHeight;
	bool bindlessTexturesEnabled;
	VkPhysicalDeviceFeatures enabledFeatures;
	float maxSamplerAnisotropy;
	VkQueue queue;
	unsigned int queueFamilyIndex;
	VkQueue transferQueue;
	unsigned int transferQueueFamilyIndex;
	bool hasDedicatedTransferQueue;
	unsigned int width;
	unsigned int height;
	float renderScaleEffectivePercent;
	unsigned int viewCount;
	VkFormat colourFormat;
};

// Runs rsINITIALIZE and rsRWINITIALIZE against the device the OpenXR session
// already created.
bool Initialise(const VulkanContext &context,
	bool *renderTargetStartupFailure = nullptr);

// Completes the one-time game/frontend setup before OpenXR starts asking the
// game for frames.  InitialiseOnceAfterRW can take hundreds of milliseconds;
// doing it from Step would leave an already-begun XR frame open for that whole
// time and make the compositor reproject a half-transitioned startup image.
bool PrepareFrontendBeforeFrames(void);

// Controller state pushed in from the OpenXR layer once per frame. CapturePad
// turns it into the game's pad state, which is the same seam the desktop build
// uses for its tracked controllers.
struct PadInput
{
	struct Pose
	{
		float position[3];
		float orientation[4];
		bool valid;
	};

	float leftStickX = 0.0f, leftStickY = 0.0f;
	float rightStickX = 0.0f, rightStickY = 0.0f;
	float leftTrigger = 0.0f, rightTrigger = 0.0f;
	float leftGrip = 0.0f, rightGrip = 0.0f;
	float rawLeftGrip = 0.0f, rawRightGrip = 0.0f;
	float leftGripForce = 0.0f, rightGripForce = 0.0f;
	float leftTrackpadX = 0.0f, leftTrackpadY = 0.0f;
	float rightTrackpadX = 0.0f, rightTrackpadY = 0.0f;
	float leftTrackpadForce = 0.0f, rightTrackpadForce = 0.0f;
	bool leftTrackpadTouch = false, rightTrackpadTouch = false;
	bool leftTriggerTouch = false, rightTriggerTouch = false;
	bool leftThumbTouch = false, rightThumbTouch = false;
	bool hasCapacitiveTouch = false;
	bool leftTrackpadClick = false, rightTrackpadClick = false;
	bool a = false, b = false, x = false, y = false;
	bool menu = false;
	bool rawMenu = false;
	bool leftStickClick = false, rightStickClick = false;
	int detectedController = 0;
	bool detectedControllerKnown = false;
	Pose gripPose[2] = {};
	Pose aimPose[2] = {};
	Pose palmPose[2] = {};
};

// Controller remapping. Every remappable physical input the game reads as a
// button drives one of GTA III's pad buttons or Pause/Menu, and the CONTROLS
// page of the VR menu decides which per controller profile. It is an on-foot
// feature: the VR driving layer reads X, A and B straight from the controller
// for the radio, the handbrake and the drive-by weapon, so a vehicle keeps the
// shipped assignment rather than firing a moved binding alongside the gesture.
// The thumbsticks and weapon triggers remain outside on-foot remapping.
enum eVrPadSource
{
	VR_PAD_SOURCE_A = 0,
	VR_PAD_SOURCE_B,
	VR_PAD_SOURCE_X,
	VR_PAD_SOURCE_Y,
	VR_PAD_SOURCE_LEFT_TRIGGER,
	VR_PAD_SOURCE_RIGHT_TRIGGER,
	VR_PAD_SOURCE_LEFT_GRIP,
	VR_PAD_SOURCE_RIGHT_GRIP,
	VR_PAD_SOURCE_LEFT_STICK_CLICK,
	VR_PAD_SOURCE_RIGHT_STICK_CLICK,
	VR_PAD_SOURCE_LEFT_TRACKPAD_CLICK,
	VR_PAD_SOURCE_RIGHT_TRACKPAD_CLICK,
	VR_PAD_SOURCE_LEFT_MENU,
	VR_PAD_SOURCE_COUNT
};

// The PlayStation pad buttons (plus Pause/Menu) a source can be routed to.
enum eVrPadTarget
{
	VR_PAD_TARGET_NONE = 0,
	VR_PAD_TARGET_SQUARE,
	VR_PAD_TARGET_CROSS,
	VR_PAD_TARGET_CIRCLE,
	VR_PAD_TARGET_TRIANGLE,
	VR_PAD_TARGET_L1,
	VR_PAD_TARGET_R1,
	VR_PAD_TARGET_L2,
	VR_PAD_TARGET_R2,
	VR_PAD_TARGET_L3,
	VR_PAD_TARGET_R3,
	VR_PAD_TARGET_PAUSE_MENU,
	VR_PAD_TARGET_COUNT
};

int VrPadBinding(int source);
int VrPadBindingForContext(int source, bool inVehicle);
int VrPadBindingDefault(int source);
const char *VrPadSourceName(int source);
const char *VrControlPrompt(int action);
void VrNotifyDetectedController(int controllerType, bool known);
void VrResolveActivePadInput(PadInput &pad);
int VrGetEffectiveControllerType(void);
int VrGetDetectedControllerType(void);
bool VrIsDetectedControllerKnown(void);
bool VrControlsCanDeleteActiveProfile(void);
bool VrControlsIsDeleteProfileRow(int rowIndex);
const char *VrControlsActiveProfileName(void);
bool VrControlsDeleteActiveProfileConfirmed(void);
void VrDiagramCycleController(int direction);
void VrDiagramCycleProfile(int direction);
void VrDiagramToggleLegendMode(void);
// Clears every pad button a binding can reach and rebuilds them from the
// current assignment. The triggers are the analogue accelerator and brake in a
// vehicle and belong to the weapon on foot, so the on-foot pass leaves them
// out instead of letting them arrive as a second button press.
void VrApplyPadBindings(CControllerState *state, const PadInput &input,
                        bool includeTriggers);

void SetPadInput(const PadInput &input);
const PadInput &GetPadInput(void);
// Weapon-fire vibration on one controller; forwarded to the OpenXR session.
void TriggerWeaponHaptic(int hand, float strength);
// Differentiated haptic pulse (amplitude [0..1], frequency Hz, duration ms).
void TriggerHapticPulse(int hand, float amplitude, float frequencyHz, float durationMs);
// Localized haptic pulse (0=main, 1=trigger, 2=thumb on Meta Touch Pro; falls back to main).
void TriggerLocalizedHapticPulse(int hand, int location, float amplitude, float frequencyHz, float durationMs);
// Procedural PCM haptics via XR_FB_haptic_pcm (when supported) + profile event dispatch.
bool IsHapticPcmSupported(void);
void TriggerHapticPcm(int hand, const float *samples, unsigned int sampleCount,
                      float sampleRate, bool append = false);
void TriggerHapticEvent(int hand, int eventId, float intensityScale = 1.0f);
// Section 3 input, southpaw, grip-toggle, and haptic strength controls.
float VrStickDeadzone(void);
float VrStickResponseCurve(void);
bool VrSouthpawEnabled(void);
float VrHapticStrengthScale(void);
bool VrDrivingGripToggleEnabled(void);
bool VrForegripToggleEnabled(void);
bool VrVehicleRemappingEnabled(void);
// Apply a curated VR comfort preset (0=Seated, 1=Standard, 2=Full Physical) and persist to vr_settings.ini.
void ApplyVrComfortPreset(int presetId);
// Preferred display refresh rate in Hz; forwarded to the OpenXR session.
void SetPreferredRefreshRate(int hz);
int GetSupportedRefreshRates(int *outRates, int maxRates);

// Renders the native Quest tracked hands after the world/effects pass. The
// function is a no-op in cinema mode and until both OpenXR and the player
// camera have produced a valid pose for the current frame.
void RenderTrackedHands(void);

// Play-space frame a wrist panel rides: the rendered hand's, not the
// controller's. They differ whenever the weapon layer has moved a hand onto a
// grip or a socket. Axes follow the OpenXR grip convention -- +X across the
// palm, +Y out of its back, +Z back towards the wrist. False when there is no
// tracked hand to place anything on.
bool VrGetWristVehicleAnchorPose(float position[3], float right[3],
                                 float up[3], float forward[3]);
bool VrGetWristAnchorPose(int hand, float position[3], float side[3],
                          float palmUp[3], float backward[3]);

// Predicted display time of the frame about to be stepped, in nanoseconds.
// Drives the game clock: it is vsync-quantised where the wall clock jitters
// with scheduling, and that jitter reads as world motion stuttering in the
// headset. Pass 0 to fall back to the wall clock.
void SetFrameTimeNs(long long ns);

// Horizontal field of view of one eye, degrees. The game's sprite and
// screen mathematics run against it during rendering, as on the desktop.
void SetEyeFovDeg(float fov);

// The game camera's view window (tangent of the half angles). The Im2D plane
// has to subtend exactly this, or screen coordinates map to the wrong
// direction and world sprites drift as the player moves.
void GetIm2DViewWindow(float *x, float *y);

// Desktop debug overlay port (vrdebug.cpp): chord handling + FPS smoothing,
// then the RGBA pixel block for the compositor quad layer (nil = hidden).
void VrDebugUpdate(const PadInput &input);
const unsigned char *VrDebugPixels(int *width, int *height);
const unsigned char *VrSimulationRecordingPixels(void);
bool VrMenuConsumesInput(void);
bool VrIsMenuVisible(void);
bool VrIsMenuFromFrontend(void);
bool VrIsWelcomeFirstRunActive(void);
int VrGetMenuPage(void);
void VrSelectPdaPage(int page);
void VrDispatchPdaRowAction(int visibleRowIndex, int actionMode);
bool VrPdaNavigateBack(void);
bool VrPdaCyclePage(int direction);
bool VrPdaCanCyclePage(int *curPageOut, int *totalPagesOut);
void VrOpenPdaMenu(void);
void VrClosePdaMenu(void);
const unsigned char *VrRadioGlyph(char character);
bool VrColorFilterEnabled(void);
bool VrViceCityColorEnabled(void);
bool VrFxaaEnabled(void);
// Build a mip chain for textures whose TXD carries a single level.
bool VrGenerateMipmaps(void);
// Saved benchmark control for proven-opaque world pipeline selection.
int VrWorldLodMode(void);
bool VrLodFadeTransitions(void);
bool VrFxaaIntegerStencil(void);
bool VrOpaqueWorldAlphaFastPath(void);
bool VrOpaqueOrderExperiment(void);
bool VrWorldOcclusion(void);
bool VrWorldBackface(void);
bool VrStaticInstances(void);
bool VrOpaqueMeshBatch(void);
bool VrMaskedAlphaPassSkip(void);
// The PS2 two-pass alpha rule for masked geometry.
bool VrPs2AlphaTest(void);
// Hands the backend the game's point lights for per-pixel lighting; call
// once per frame before Step. Pushes an empty list when the player has the
// setting off.
void VrPushDynamicLights(void);
// Renderer counters in logcat, off unless asked for.
bool VrRenderDiagnostics(void);
// Mip bias for masked geometry, in half levels.
int VrFoliageSoftness(void);
// How a cutscene is presented: 0 the flat theater screen, 1 stereo from
// the director camera.
int VrCutsceneMode(void);
// Which camera a stereo cutscene is watched from: 0 the director's own,
// 1 and up the staged actors. The player cycles it with R3.
int VrCutsceneCamera(void);
// The cutscene actor the eye is sitting inside, or null. Its head is
// collapsed for that frame so the shot is not filmed from inside a face.
void *VrCutsceneCameraActor(void);
// The director camera plus one per staged head.
int VrCutsceneCameraCount(void);
// Per-model cutscene camera-anchor calibration. Press L3+R3 during a stereo
// cutscene to enter/exit. While active, the sticks nudge the selected model's
// anchor; A saves to app storage and B cancels. Offsets are centimetres in the
// actor-local horizontal frame and are reused for that model in future scenes.
bool VrCutsceneCameraAnchorCalibrationActive(void);
bool VrStartCutsceneCameraAnchorCalibration(void);
void VrAdjustCutsceneCameraAnchor(float sideCm, float forwardCm, float heightCm);
bool VrSaveCutsceneCameraAnchorCalibration(void);
void VrCancelCutsceneCameraAnchorCalibration(void);
void VrGetCutsceneCameraAnchorCalibrationStatus(char *modelName,
    int modelNameSize, float *sideCm, float *forwardCm, float *heightCm,
    int *modelIndex);
int VrSpatialAaMode(void);
// Wrist panels: the minimap and the money/health/wanted readout, each on its
// own arm. Index with the WRIST_PANEL_* values from librw's rwvk.h.
bool VrWristPanelEnabled(int panel);
bool VrWristPanelUnderside(int panel);
// Which wrist a panel is worn on, and where exactly it sits there. Nothing
// about a grip pose locates the wrist behind it, so this is calibrated in the
// HUD menu. The values belong to the side of the wrist in use, not to a hand:
// only the left hand is ever calibrated and the right one mirrors it.
int VrWristPanelHand(int panel);
// True when the worn panels are only shown while the player is looking at
// them, so an arm at rest carries nothing. One answer for the whole set.
bool VrWristPanelGazeReveal(void);
// The reveal range, in metres.
float VrWristPanelGazeRange(void);
// How much of the panel the glance has brought up, 0 to 1. The quad is
// drawn at this alpha so the panel fades in rather than appearing.
float VrWristPanelOpacity(int panel);
// Whether the panels stay on the arms behind a wheel. Only immersive driving
// keeps the hands where a panel can be read, so that is the one case it covers.
bool VrWristPanelsInVehicle(void);
void VrGetWristPanelCalibration(int panel, float *alongCm, float *acrossCm,
                                float *liftCm, float *pitchDeg, float *yawDeg,
                                float *rollDeg, float *scale);
// The weapon icon and ammo counter in the corner of the interface, and the
// clock above them. Both are switches of their own on the headset.
bool VrHudWeaponPanelEnabled(void);
bool VrDistanceFogEnabled(void);
// Colour of the ammo readout, chosen on its calibration page.
void VrWristAmmoColour(unsigned char *red, unsigned char *green,
                       unsigned char *blue);
bool VrHudClockEnabled(void);
bool VrGameplayHudEnabled(void);
// Puts the interface plane on a wrist and hands back that panel's texture to
// bind, or null when there is nothing to show yet; End restores the
// head-locked plane. Each call also asks the backend to render the panel at
// the top of the next frame -- that request is one-shot on purpose.
// hand: -1 uses the panel own setting, 0/1 places it on that arm instead.
void *BeginVrWristPanel(int panel, float centreX, float centreY, float width,
                        float height, int hand = -1);
void EndVrWristPanel(void);
void VrGetGameplayHudSettings(int *widthPercent, int *scalePercent,
                              int *offsetXCm, int *offsetYCm);
bool VrUsesHeadRelativeMovement(void);
// Last active stick direction before HMD yaw is applied; retained on release
// so directional animation groups can blend to idle without facing forward.
bool VrGetOnFootAnimationAngle(float *angle);
// HEAD DIRECTED (or hand-oriented): Tommy is reoriented onto the movement direction.
bool VrUsesHeadDirectedMovement(void);
// Returns 0 (left hand), 1 (right hand), or -1 (head/body) for movement orientation.
int VrMovementOrientationHand(void);
bool VrTeleportLocomotionEnabled(void);
bool VrConsumeOnboardingStartRequest(void);
void VrMarkOnboardingCompleted(void);
bool VrHeadBobbingEnabled(void);
// Full-body IK is opt-in; OFF preserves the shipped floating hands.
bool VrBodyIKEnabled(void);
// Separate vehicle option: keep the native seated lower body/torso and solve
// the skinned arms to the same final vehicle hand poses used by floating hands.
bool VrVehicleBodyIKEnabled(void);
bool VrUsesExperimentalHeadTurning(void);
float VrHeadTurnScale(void);
bool VrUsesSnapTurn(void);
float VrSmoothTurnScale(void);
int VrSnapTurnAngleDegrees(void);
float VrScopeZoomFactor(void);

// Frontend, loading and cinematic frames are flat content. They are rendered
// once and submitted to both eyes on a world-locked cinema quad instead of
// being interpreted as an immersive stereo world.
struct FlatscreenHudOverrides {
	bool gameplayHud = true;
	bool weaponPanel = true;
	bool clock = true;
	bool areaName = true;
	bool vehicleName = true;
	bool missionTitle = true;
	bool missionPassed = true;
	bool tips = true;
	bool radioStation = true;
};

bool VrShouldUseTheaterMode(void);
void SetNonVrFlatscreenMode(bool enabled);
bool IsNonVrFlatscreenMode(void);
void SetFlatscreenHudOverrides(const FlatscreenHudOverrides &overrides);
void SetFlatscreenLoadingFrameCallbacks(bool (*onBeginFrame)(void),
                                        void (*onPresentFrame)(void));
bool VrHasPendingPdaGameTransition(void);
bool VrHasTrackedSceneCamera(void);

// The basis the frame is actually rendered with, in game space. Effects that
// ask what is in front of the viewer have to read this rather than TheCamera:
// the gameplay camera's own matrix keeps the heading the character faces, and
// that heading stops following the player the moment the headset turns instead
// of the stick. Any pointer may be nil. False when the game camera is the view.
bool VrGetViewBasis(float position[3], float right[3], float up[3],
                    float forward[3]);
// Exact on-foot world anchor submitted to librw::setFirstPersonAnchor.
// Body IK uses this to measure room-scale without reconstructing offsets.
bool VrGetOnFootBodyAnchor(float position[3]);
bool VrGetOnFootSkeletonHead(float position[3]);
bool VrUsesFixedButtonCrouch();
void VrGetXboxHeadOffset(float *forward, float *height, float *side);
float VrXboxBodyYawDegrees();
bool VrXboxKnockdownLockEnabled();
bool VrXboxKnockdownBoneViewEnabled();
// Fall/get-up presentation, including head-height/tilt recovery. The remaining
// yaw comfort correction never blocks tracked hands, holsters or body IK.
bool VrKnockdownPresentationActive(void);
bool VrKnockdownTiltEnabled(void);
void VrToggleKnockdownTilt(void);
bool VrImmersiveFallViewEnabled(void);
void VrToggleImmersiveFallView(void);
bool VrComfortCurbDragRecoveryEnabled(void);
void VrToggleComfortCurbDragRecovery(void);

// Latch the pose being held now as the neutral one. A player who started
// seated and then stood up is riding an eye height taken while seated until
// this runs.
void VrRecenterView(void);

// A pad looks behind on R3 and crouches on L3. Both are off on foot in VR,
// where the view is the player's own head and the two clicks recenter it
// instead; the CONTROLS page hands either behaviour back.
bool VrStickLookBehindEnabled(void);
bool VrStickCrouchEnabled(void);
bool VrCrouchJustDown(void);
bool VrComfortVignetteEnabled(void);
int VrComfortVignetteStrengthPercent(void);
bool VrSeatedModeEnabled(void);
float VrSeatedHeightOffsetMeters(void);
bool VrPhysicalCrouchEnabled(void);
bool VrPhysicalCrouchActive(void);
float VrPhysicalCrouchDrop(void);
bool VrButtonCrouchActive(void);
void VrSetButtonCrouchActive(bool active);
bool VrVirtualStockEnabled(void);
bool VrAimSmoothingEnabled(void);
float VrTheaterAspectRatio(void);

// One iteration of the game's gGameState machine, including rsIDLE. Must be
// called between vulkan::beginFrame and vulkan::endFrame.
void Step(void);

// True once the game asked to exit.
bool WantsToQuit(void);

void Shutdown(void);

} // namespace androidgame
