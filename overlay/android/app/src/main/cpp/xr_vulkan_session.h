#pragma once

struct android_app;

#include <vulkan/vulkan.h>

// OpenXR session bound to a Vulkan device, targeting a single two-layer
// swapchain rendered with VK_KHR_multiview.
//
// Android/Quest session integration. The Windows Vulkan bring-up uses the same
// librw renderer and stereo math through its own platform entry point; full
// game session/input integration remains here until the Windows game port.
namespace xrvk {

inline constexpr int kRenderScalePresets[] = { 50, 75, 90, 100, 125, 150, 175 };

// Creates the loader, instance, system, Vulkan device and session. Safe to
// call once the activity exists; does not require a window surface.
bool create(android_app *app);
void destroy(void);

// Drains the OpenXR event queue and tracks session state. Returns false when
// the runtime has asked the application to exit.
bool pollEvents(void);

// Fires a vibration burst on one controller (0 = left, 1 = right).
// Amplitude 0..1, frequency in Hz, duration in milliseconds. Safe to call
// any time; quietly does nothing before the session is focused.
void triggerHaptic(int hand, float amplitude, float frequencyHz, float durationMs);

// Localized haptic output target for Meta Touch Pro (XR_FB_touch_controller_pro).
// Falls back to the main grip motor on controllers without localized actuators.
enum HapticLocation
{
	HAPTIC_LOCATION_MAIN = 0,
	HAPTIC_LOCATION_TRIGGER = 1,
	HAPTIC_LOCATION_THUMB = 2,
};
bool isLocalizedHapticSupported(void);
void triggerLocalizedHaptic(int hand, int location, float amplitude,
                            float frequencyHz, float durationMs);

// Streams PCM haptic samples via XR_FB_haptic_pcm when supported; falls back
// to a proportional standard vibration pulse otherwise.
bool isHapticPcmSupported(void);
void triggerHapticPcm(int hand, const float *samples, unsigned int sampleCount,
                      float sampleRate, bool append = false);

// Sets the preferred display refresh rate (Hz). The session requests the
// closest rate the runtime offers and keeps retrying until confirmed. Safe
// to call any time.
void setPreferredDisplayRefreshRate(float hz);

// Returns the number of display refresh rates supported by the device, copied
// into outRates up to maxRates. Returns 0 if rates cannot be enumerated.
int getSupportedDisplayRefreshRates(float *outRates, int maxRates);

// OpenXR performance hint for the standalone runtime. Auto leaves a fresh
// session entirely under runtime control; the two explicit modes provide
// performance-policy hints for profiling and demanding traffic scenes.
enum PerformanceMode
{
	PERFORMANCE_MODE_AUTO = 0,
	PERFORMANCE_MODE_SUSTAINED_HIGH = 1,
	PERFORMANCE_MODE_BOOST = 2,
};
void setPerformanceMode(int mode);
int getPerformanceMode(void);
// Independent GPU clock-policy hint. BOOST is persistent for the session;
// the Quest runtime remains free to thermally throttle it.
void setGpuPerformanceMode(int mode);
int getGpuPerformanceMode(void);
int getActiveGpuPerformanceMode(void);
bool isPerformanceModeSupported(void);

bool isPerformanceBoostBlocked(void);
// Effective hint in this session, or -1 when no complete hint was applied.
// This can differ from getPerformanceMode(): OpenXR has no "clear hint" call,
// so returning to Auto after an explicit mode needs a session restart to
// restore the runtime's true default policy.
int getActivePerformanceMode(void);

// Fixed/dynamic foveated rendering via XR_FB_foveation + VK_EXT_fragment_density_map.
// 0 = OFF, 1 = LOW, 2 = MEDIUM, 3 = HIGH, 4 = DYNAMIC (up to HIGH).
enum FoveationLevel
{
	FOVEATION_LEVEL_OFF = 0,
	FOVEATION_LEVEL_LOW = 1,
	FOVEATION_LEVEL_MEDIUM = 2,
	FOVEATION_LEVEL_HIGH = 3,
	FOVEATION_LEVEL_DYNAMIC = 4,
	FOVEATION_LEVEL_COUNT = 5,
};
void setFoveationLevel(int level);
int getFoveationLevel(void);
bool isFoveationSupported(void);
VkImageView getCurrentFoveationView(void);

// Eye-tracked foveation via XR_META_foveation_eye_tracked (Quest Pro) or
// cross-vendor XR_EXT_eye_gaze_interaction (PCVR eye-tracked HMDs).
bool isEyeTrackedFoveationSupported(void);
void setEyeTrackedFoveationEnabled(bool enabled);
bool getEyeTrackedFoveationEnabled(void);
bool getEyeTrackedFoveationCenter(float outCenterNorm[2][2]);

// User presence (XR_EXT_user_presence) & session focus queries for auto-pause.
bool isUserPresent(void);
bool isSessionFocused(void);

// Pose late-latching: re-queries xrLocateViews immediately before vkQueueSubmit
// to patch viewProj and head-locked Im2D matrices and sync projectionViews pose.
void setLateLatchEnabled(bool enabled);
bool getLateLatchEnabled(void);
bool queryLateLatchPose(float outViewProj[2][16], float outIm2dWorld[16],
                        float outHeadPos[3]);

// Frame-to-frame Dynamic Resolution Scaling via OpenXR imageRect sub-rect.
void setDynamicResolutionEnabled(bool enabled);
bool getDynamicResolutionEnabled(void);
float getDynamicResolutionScale(void);
void getActiveRenderExtent(unsigned int *outWidth, unsigned int *outHeight);
void feedGpuFrameTimeForDrs(float gpuMs);

// Dedicated OpenXR compositor quad layer for crisp LovePad 2001 text UI.
void setPdaCompositorLayerEnabled(bool enabled);
bool getPdaCompositorLayerEnabled(void);
bool isPdaCompositorLayerSupported(void);
void setPdaCompositorQuad(const unsigned char *rgba, int width, int height,
                          const float playPos[3], const float playQuat[4],
                          float widthMeters, float heightMeters);
void clearPdaCompositorQuad(void);

// Compositor layer supersampling & sharpening via XR_FB_composition_layer_settings.
enum CompositorSharpeningMode
{
	COMPOSITOR_SHARPENING_OFF = 0,
	COMPOSITOR_SHARPENING_NORMAL = 1,
	COMPOSITOR_SHARPENING_QUALITY = 2,
	COMPOSITOR_SHARPENING_COUNT = 3,
};
void setCompositorSharpeningMode(int mode);
int getCompositorSharpeningMode(void);
bool isCompositorSharpeningSupported(void);

// Curved cinema screen in Theater Mode via XR_KHR_composition_layer_cylinder.
void setCurvedTheaterEnabled(bool enabled);
bool getCurvedTheaterEnabled(void);
bool isCurvedTheaterSupported(void);

// Hidden-area lens mesh early-Z culling via XR_KHR_visibility_mask.
void setVisibilityMaskEnabled(bool enabled);
bool getVisibilityMaskEnabled(void);
bool isVisibilityMaskSupported(void);
bool getVisibilityMask(int eye, const float **xyOut, unsigned int *vertexCountOut,
                       const unsigned int **indicesOut, unsigned int *indexCountOut,
                       unsigned int *generationOut);
void getCurrentEyeFovTangents(float outTanLrtb[2][4]);

// Positional timewarp depth submission via XR_KHR_composition_layer_depth
// (active when SpaceWarp is off and DepthLayerSubmit is enabled).
void setDepthLayerEnabled(bool enabled);
bool getDepthLayerEnabled(void);
bool isDepthLayerSupported(void);
bool getCurrentDepthLayerTarget(VkImageView *depthView, unsigned int *width,
                                unsigned int *height, VkFormat *depthFormat,
                                VkImage *depthImageOut = nullptr,
                                bool *supportsTransferDstOut = nullptr);
void notifyDepthLayerRecorded(bool recorded);

// Experimental Application SpaceWarp (XR_FB_space_warp).
// Off by default; when enabled on supported runtimes, submits quarter-res
// motion-vector and depth swapchains for 2x frame synthesis.
void setSpaceWarpEnabled(bool enabled);
bool getSpaceWarpEnabled(void);
bool isSpaceWarpSupported(void);
bool getCurrentSpaceWarpTargets(VkImageView *motionView, VkImageView *depthView,
                                unsigned int *width, unsigned int *height,
                                VkFormat *depthFormat);
void notifySpaceWarpRecorded(bool recorded, bool historyValid,
                             const float appDeltaPos[3] = nullptr,
                             const float appDeltaQuat[4] = nullptr);

// True once the session reached a state in which frames must be submitted.
bool shouldRender(void);

// True only inside the current immersive game frame with a focused session
// and freshly tracked position AND orientation. Rendering may deliberately
// continue with a stale position; that pose must not become a new seat origin.
bool hasTrackedGameplayHeadPose(void);

// One xrWaitFrame / xrBeginFrame / xrEndFrame cycle.
void renderFrame(void);

// The Vulkan objects the runtime created, which librw's backend adopts.
struct GraphicsContext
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

// Valid only after create() succeeded.
bool getContext(GraphicsContext *out);
// Numeric Quest workload snapshot; never includes device identifiers.
bool writeQuestProfile(const char *path);

// The menu value is only a request. OpenXR may clamp it to the runtime's
// maximum image extent or reject the large swapchain and make startup select
// a lower preset. Keep all three values visible so UI and profiler output do
// not claim 150% while the submitted image is actually smaller.
enum RenderScaleFallbackReason
{
	RENDER_SCALE_FALLBACK_NONE = 0,
	RENDER_SCALE_FALLBACK_RUNTIME_LIMIT = 1,
	RENDER_SCALE_FALLBACK_SWAPCHAIN_ALLOCATION = 2,
	RENDER_SCALE_FALLBACK_GAME_RENDERER_ALLOCATION = 3,
};

struct RenderScaleStatus
{
	int requestedPercent;
	int selectedPresetPercent;
	float effectivePercent;
	unsigned int recommendedWidth;
	unsigned int recommendedHeight;
	unsigned int actualWidth;
	unsigned int actualHeight;
	unsigned int runtimeMaxWidth;
	unsigned int runtimeMaxHeight;
	int fallbackReason;
	// Survives the recovery launch after a high-resolution game-renderer
	// allocation failed and RenderScalePercent had to be reset to 100.
	int previousFallbackRequestedPercent;
	int previousFallbackPercent;
	int previousFallbackReason;
};

bool getRenderScaleStatus(RenderScaleStatus *out);
const char *getRenderScaleFallbackReasonName(int reason);
// Called only after librw has successfully allocated its private scene/depth
// targets. A high-resolution swapchain alone is not proof that the complete
// render configuration started successfully.
void confirmRenderScaleRendererReady(void);

// Snapshot of the tracked controllers, refreshed once per frame while the
// session holds focus. Without a fresh focused sync, getInput returns neutral
// controls and invalid poses. Axes are -1..1, triggers and grips 0..1.
struct TrackedPose
{
	float position[3];
	float orientation[4];
	bool valid;
};

struct ControllerInput
{
	float leftStickX, leftStickY;
	float rightStickX, rightStickY;
	float leftTrigger, rightTrigger;
	float leftGrip, rightGrip;
	float leftGripForce, rightGripForce;
	float leftTrackpadX, leftTrackpadY;
	float rightTrackpadX, rightTrackpadY;
	float leftTrackpadForce, rightTrackpadForce;
	bool leftTrackpadTouch, rightTrackpadTouch;
	bool leftTriggerTouch, rightTriggerTouch;
	bool leftThumbTouch, rightThumbTouch;
	bool hasCapacitiveTouch;
	bool a, b, x, y;
	bool menu;
	bool leftStickClick, rightStickClick;
	int detectedController;
	bool detectedControllerKnown;
	TrackedPose gripPose[2];
	TrackedPose aimPose[2];
	TrackedPose palmPose[2];
};

void getInput(ControllerInput *out);
const char *getActiveInteractionProfilePath(void);

// Selects which OpenXR gameplay action set is synced alongside the persistent
// menu/shared action set (on_foot vs vehicle vs menu).
enum InputContext
{
	INPUT_CONTEXT_ON_FOOT = 0,
	INPUT_CONTEXT_VEHICLE = 1,
	INPUT_CONTEXT_MENU = 2,
};
void setInputContext(int context);
int getInputContext(void);
// Explicit opt-in for OpenXR hand tracking / simple-controller fallback input when motion controllers
// sleep or go out of sight (OFF by default to prevent phantom hand poses/clicks on Quest & WiVRn).
void setHandTrackingInputEnabled(bool enabled);
bool getHandTrackingInputEnabled(void);

// Draws the contents of one frame, called between swapchain image acquire and
// release with the image already waited on. viewProj holds the per-eye
// view-projection matrices, column-major, indexed by view.
//
// Keeping this a callback is what stops the OpenXR layer from having to know
// about librw or the game at all; when none is installed the bring-up scene is
// drawn instead.
// im2dWorld maps screen pixel coordinates onto a quad placed in front of the
// head, so 2D content can be projected per eye instead of written straight to
// clip space.
// headPos is the mid-eye position in play space this frame; headYaw is the
// head's rotation about the vertical (radians, 0 = play-space forward -Z,
// positive turning left). The renderer anchors the game world to the head,
// so turning in place pivots around the player's own head rather than around
// wherever the Guardian origin happens to be in the room.
// headQuat is the full head orientation (x,y,z,w) and eyeFovDeg the
// horizontal field of view of an eye in degrees; both feed the game's own
// camera and sprite mathematics the way the desktop VR layer does.
// im2dDistance is where that plane sits, needed to turn a vertex's own depth
// back into a world position.
typedef void (*FrameRenderer)(VkImage image, VkImageView view,
                              const float viewProj[2][16],
                              const float im2dWorld[16], float im2dDistance,
                              const float headPos[3], float headYaw,
                              const float headQuat[4], float eyeFovDeg,
                              const float eyePos[2][3],
                              const float eyeQuat[2][4]);
void setFrameRenderer(FrameRenderer renderer);

// Selects how the frame just rendered is submitted. Immersive gameplay uses
// the stereo projection layer; frontend and cinematic frames use array layer
// zero as one shared image on a world-locked cinema quad.
void setTheaterMode(bool enabled);
// Actual synthetic benchmark render mode, distinct from the menu preference.
bool isReplayForwardViewActive(void);

// Predicted display time of the frame currently being rendered, in
// nanoseconds. Zero before the first frame. Vsync-quantised, which makes it
// the right clock to drive game time from: wall-clock deltas jitter with
// scheduling while frames present on exact display intervals, and the
// difference reads as the world stuttering.
long long getPredictedDisplayTimeNs(void);

// RGBA pixels for the head-locked UI overlay quad, or nullptr to hide it.
// Compact diagnostics/settings use 512x128; full menus use 1024x768.
void setDebugOverlay(const unsigned char *rgba, int width, int height,
                     const unsigned char *recordingRgba = nullptr);

// Meta runtime app timings. When XR_META_performance_metrics is exposed these
// are the runtime's own CPU/GPU frame times, sampled after xrEndFrame. The
// Vulkan backend also keeps an independent timestamp pair for validation and
// as a fallback on runtimes without the extension.
struct PerformanceMetrics
{
	float appCpuFrameMs;
	float appGpuFrameMs;
	float displayRefreshRateHz;
	bool appCpuFrameValid;
	bool appGpuFrameValid;
};
void setPerformanceMetricsEnabled(bool enabled);
bool getPerformanceMetrics(PerformanceMetrics *out);

} // namespace xrvk
