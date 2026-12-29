#pragma once

#include "xr_vulkan_session.h"
#include "XrMath.h"
#include "XrReferenceSpacePolicy.h"
#include "VrControllerProfiles.h"
#include "VrDynamicResolution.h"
#include "VrEyeGaze.h"
#include "VrLateLatch.h"
#include "TheaterAnchor.h"
#include "VulkanPolicy.h"
#include "LegacyColour.h"
#include "StandaloneDeviceProfile.h"
#include "platform_android.h"

#ifdef __ANDROID__
#include <android_native_app_glue.h>
#endif
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <stdint.h>
#include <vector>

#define XR_CHECK(expr, what) \
	do { \
		XrResult xrCheckResult = (expr); \
		if(XR_FAILED(xrCheckResult)){ \
			LOGE("%s failed: %d", what, (int)xrCheckResult); \
			return false; \
		} \
	} while(0)

#define VK_CHECK(expr, what) \
	do { \
		VkResult vkCheckResult = (expr); \
		if(vkCheckResult != VK_SUCCESS){ \
			LOGE("%s failed: %d", what, (int)vkCheckResult); \
			return false; \
		} \
	} while(0)

namespace xrvk {
namespace detail {

using namespace XrMath;

// One atlas and upload submission serve the menu/profiler and recording HUD.
inline constexpr int kDebugMenuHeight = 768;
inline constexpr int kRecordingHudWidth = 512;
inline constexpr int kRecordingHudHeight = 64;
inline constexpr float kTargetDisplayRefreshRateHz = 72.0f;

// ---------------------------------------------------------------------------
// Bring-up geometry
// ---------------------------------------------------------------------------

struct Vertex { float position[3]; float normal[3]; };

inline constexpr Vertex kCubeVertices[] = {
	// +X
	{{ 0.5f,-0.5f,-0.5f},{ 1, 0, 0}}, {{ 0.5f, 0.5f,-0.5f},{ 1, 0, 0}},
	{{ 0.5f, 0.5f, 0.5f},{ 1, 0, 0}}, {{ 0.5f,-0.5f, 0.5f},{ 1, 0, 0}},
	// -X
	{{-0.5f,-0.5f, 0.5f},{-1, 0, 0}}, {{-0.5f, 0.5f, 0.5f},{-1, 0, 0}},
	{{-0.5f, 0.5f,-0.5f},{-1, 0, 0}}, {{-0.5f,-0.5f,-0.5f},{-1, 0, 0}},
	// +Y
	{{-0.5f, 0.5f,-0.5f},{ 0, 1, 0}}, {{-0.5f, 0.5f, 0.5f},{ 0, 1, 0}},
	{{ 0.5f, 0.5f, 0.5f},{ 0, 1, 0}}, {{ 0.5f, 0.5f,-0.5f},{ 0, 1, 0}},
	// -Y
	{{-0.5f,-0.5f, 0.5f},{ 0,-1, 0}}, {{-0.5f,-0.5f,-0.5f},{ 0,-1, 0}},
	{{ 0.5f,-0.5f,-0.5f},{ 0,-1, 0}}, {{ 0.5f,-0.5f, 0.5f},{ 0,-1, 0}},
	// +Z
	{{-0.5f,-0.5f, 0.5f},{ 0, 0, 1}}, {{ 0.5f,-0.5f, 0.5f},{ 0, 0, 1}},
	{{ 0.5f, 0.5f, 0.5f},{ 0, 0, 1}}, {{-0.5f, 0.5f, 0.5f},{ 0, 0, 1}},
	// -Z
	{{-0.5f,-0.5f,-0.5f},{ 0, 0,-1}}, {{-0.5f,-0.5f,-0.5f},{ 0, 0,-1}},
	{{-0.5f, 0.5f,-0.5f},{ 0, 0,-1}}, {{ 0.5f, 0.5f,-0.5f},{ 0, 0,-1}},
};

inline constexpr uint16_t kCubeIndices[] = {
	 0, 1, 2,  0, 2, 3,      4, 5, 6,  4, 6, 7,
	 8, 9,10,  8,10,11,     12,13,14, 12,14,15,
	16,17,18, 16,18,19,     20,21,22, 20,22,23,
};

struct PushConstants { Mat4 model; float tint[4]; };

// ---------------------------------------------------------------------------
// Shared session state
// ---------------------------------------------------------------------------

struct SwapchainImage
{
	VkImage image;
	VkImageView view;
	VkImage foveationImage;
	VkImageView foveationView;
	VkFramebuffer framebuffer;
	VkCommandBuffer commandBuffer;
	VkFence fence;
	VkBuffer uniformBuffer;
	VkDeviceMemory uniformMemory;
	void *uniformMapped;
	VkDescriptorSet descriptorSet;
};

struct State
{
	XrInstance instance = XR_NULL_HANDLE;
	XrSystemId systemId = XR_NULL_SYSTEM_ID;
	XrSession session = XR_NULL_HANDLE;
	XrSpace space = XR_NULL_HANDLE;
	XrReferenceSpaceType primarySpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
	bool hasLocalFloorExt = false;
	bool localFloorAllowed = false;
	XrSessionState sessionState = XR_SESSION_STATE_UNKNOWN;
	bool running = false;
	bool exitRequested = false;

	XrViewConfigurationView viewConfigs[2];
	// STAGE is preferred because a standing game wants a floor-relative origin,
	// but it depends on a configured play area and stops reporting a valid
	// position without one. LOCAL always tracks, so it is kept as a fallback.
	XrSpace localSpace = XR_NULL_HANDLE;
	XrSpace viewSpace = XR_NULL_HANDLE;

	// Head-locked UI overlay quad. The swapchain is allocated for the largest
	// menu; a smaller imageRect carries the compact diagnostic/settings strip.
	XrSwapchain debugSwapchain = XR_NULL_HANDLE;
	std::vector<VkImage> debugImages;
	int debugWidth = 0, debugHeight = 0;
	int debugContentWidth = 0, debugContentHeight = 0;
	VkBuffer debugStaging = VK_NULL_HANDLE;
	VkDeviceMemory debugStagingMemory = VK_NULL_HANDLE;
	void *debugStagingMapped = nullptr;
	VkCommandBuffer debugCommand = VK_NULL_HANDLE;
	VkFence debugFence = VK_NULL_HANDLE;
	bool debugSubmissionPending = false;
	bool debugVisible = false;
	bool recordingVisible = false;
	XrTime lastCompactDebugUploadTime = 0;
	XrSwapchain swapchain = XR_NULL_HANDLE;
	int64_t swapchainFormat = 0;
	VkFormat attachmentFormat = VK_FORMAT_UNDEFINED;
	uint32_t renderWidth = 0;
	uint32_t renderHeight = 0;
	int renderScaleRequestedPercent = 100;
	int renderScaleSelectedPresetPercent = 100;
	float renderScaleEffectivePercent = 100.0f;
	uint32_t renderScaleRecommendedWidth = 0;
	uint32_t renderScaleRecommendedHeight = 0;
	uint32_t renderScaleRuntimeMaxWidth = 0;
	uint32_t renderScaleRuntimeMaxHeight = 0;
	int renderScaleFallbackReason = RENDER_SCALE_FALLBACK_NONE;
	int previousRenderScaleFallbackRequestedPercent = 0;
	int previousRenderScaleFallbackPercent = 0;
	int previousRenderScaleFallbackReason = RENDER_SCALE_FALLBACK_NONE;

	VkInstance vkInstance = VK_NULL_HANDLE;
	VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	bool fragmentStoresAndAtomicsEnabled = false;
	bool hasFoveationExt = false;
	bool hasEyeTrackedFoveationExt = false;
	bool eyeTrackedFoveationSupported = false;
	bool eyeTrackedFoveationEnabled = true;
	bool hasEyeGazeExt = false;
	bool eyeGazeSupported = false;
	XrAction eyeGazeAction = XR_NULL_HANDLE;
	XrSpace eyeGazeSpace = XR_NULL_HANDLE;
	float smoothedEyeGazeUv[2][2] = { { 0.5f, 0.5f }, { 0.5f, 0.5f } };
	bool hasSmoothedEyeGaze = false;
	bool hasUserPresenceExt = false;
	bool userPresenceSupported = false;
	bool userPresent = true;
	bool hasViveFocus3Ext = false;
	bool hasGenericControllerExt = false;
	char systemName[XR_MAX_SYSTEM_NAME_SIZE] = {};
	uint32_t maxLayerCount = 8;

	// Pose late-latching state (updated per immersive frame).
	bool lateLatchEnabled = true;
	bool inImmersiveFrame = false;
	bool framePoseLatched = false;
	XrSpace frameSubmitSpace = XR_NULL_HANDLE;
	XrView frameInitialViews[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
	XrView frameLatchedViews[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
	float frameIm2dDistance = 2.0f;
	float frameViewWindowX = 0.6f;
	float frameViewWindowY = 0.6f;

	// Dynamic Resolution Scaling (imageRect sub-rect).
	bool drsEnabled = false;
	VrDynamicResolution::State drsState;
	uint32_t activeRenderWidth = 0;
	uint32_t activeRenderHeight = 0;

	// Dedicated OpenXR compositor quad for crisp LovePad 2001 text screens.
	bool pdaCompositorLayerEnabled = true;
	XrSwapchain pdaSwapchain = XR_NULL_HANDLE;
	std::vector<VkImage> pdaImages;
	int pdaSwapWidth = 0, pdaSwapHeight = 0;
	VkBuffer pdaStaging = VK_NULL_HANDLE;
	VkDeviceMemory pdaStagingMemory = VK_NULL_HANDLE;
	void *pdaStagingMapped = nullptr;
	VkCommandBuffer pdaCommand = VK_NULL_HANDLE;
	VkFence pdaFence = VK_NULL_HANDLE;
	bool pdaSubmissionPending = false;
	bool pdaVisible = false;
	XrPosef pdaPose = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
	float pdaWidthMeters = 0.16f;
	float pdaHeightMeters = 0.10f;
	bool pdaSwapchainFailed = false;
	bool fragmentDensityMapEnabled = false;
	bool fragmentDensityMapDynamicEnabled = false;
	bool fragmentShadingRateEnabled = false;
	bool vrsLayered = false;
	uint32_t vrsTexelWidth = 16;
	uint32_t vrsTexelHeight = 16;
	bool bindlessTexturesEnabled = false;
	bool foveationSwapchainReady = false;
	PFN_xrCreateFoveationProfileFB createFoveationProfile = nullptr;
	PFN_xrDestroyFoveationProfileFB destroyFoveationProfile = nullptr;
	PFN_xrUpdateSwapchainFB updateSwapchain = nullptr;
	PFN_xrGetFoveationEyeTrackedStateMETA getFoveationEyeTrackedState = nullptr;
	int requestedFoveationLevel =
#ifdef __ANDROID__
		FOVEATION_LEVEL_MEDIUM;
#else
		FOVEATION_LEVEL_OFF;
#endif
	VkImageView currentFoveationView = VK_NULL_HANDLE;
	bool hasCompositionLayerSettingsExt = false;
	int compositorSharpeningMode = COMPOSITOR_SHARPENING_NORMAL;
	bool hasCylinderLayerExt = false;
	bool curvedTheaterEnabled = true;
	bool hasVisibilityMaskExt = false;
	bool visibilityMaskEnabled = true;
	PFN_xrGetVisibilityMaskKHR getVisibilityMaskFn = nullptr;
	std::vector<float> visibilityMaskVertices[2];
	std::vector<uint32_t> visibilityMaskIndices[2];
	uint32_t visibilityMaskGeneration = 0;
	float currentEyeFovTanLrtb[2][4] = {};
	bool hasDepthLayerExt = false;
	bool depthLayerReady = false;
	bool depthLayerEnabled = false;
	bool depthLayerFrameSubmitted = false;
	bool depthLayerRecordedByRenderer = false;
	uint32_t depthLayerWidth = 0;
	uint32_t depthLayerHeight = 0;
	VkFormat depthLayerFormat = VK_FORMAT_UNDEFINED;
	XrSwapchain depthLayerSwapchain = XR_NULL_HANDLE;
	std::vector<VkImage> depthLayerImages;
	std::vector<VkImageView> depthLayerViews;
	bool depthLayerSupportsTransferDst = false;
	VkImageView currentDepthLayerView = VK_NULL_HANDLE;
	VkImage currentDepthLayerImage = VK_NULL_HANDLE;
	bool currentDepthLayerTransferDst = false;
	bool hasPalmPoseExt = false;
	bool palmPoseSupported = false;
	bool hasHapticPcmExt = false;
	PFN_xrGetDeviceSampleRateFB getDeviceSampleRate = nullptr;
	bool hasSpaceWarpExt = false;
	bool spaceWarpReady = false;
	bool spaceWarpEnabled = false;
	bool spaceWarpFrameSubmitted = false;
	bool spaceWarpHistoryValid = false;
	bool spaceWarpRecordedByRenderer = false;
	bool spaceWarpHistoryValidByRenderer = false;
	XrPosef spaceWarpAppDeltaPose = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
	uint32_t spaceWarpWidth = 0;
	uint32_t spaceWarpHeight = 0;
	VkFormat spaceWarpDepthFormat = VK_FORMAT_UNDEFINED;
	XrSwapchain spaceWarpMotionSwapchain = XR_NULL_HANDLE;
	XrSwapchain spaceWarpDepthSwapchain = XR_NULL_HANDLE;
	std::vector<VkImageView> spaceWarpMotionViews;
	std::vector<VkImage> spaceWarpDepthImages;
	std::vector<VkImageView> spaceWarpDepthViews;
	bool spaceWarpDepthSupportsTransferDst = false;
	VkImageView currentSpaceWarpMotionView = VK_NULL_HANDLE;
	VkImageView currentSpaceWarpDepthView = VK_NULL_HANDLE;
	uint32_t queueFamily = 0;
	VkQueue queue = VK_NULL_HANDLE;
	uint32_t transferQueueFamily = 0;
	VkQueue transferQueue = VK_NULL_HANDLE;
	bool hasDedicatedTransferQueue = false;

	VkCommandPool commandPool = VK_NULL_HANDLE;
	VkRenderPass renderPass = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	VkPipeline pipeline = VK_NULL_HANDLE;
	VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;

	VkImage depthImage = VK_NULL_HANDLE;
	VkDeviceMemory depthMemory = VK_NULL_HANDLE;
	VkImageView depthView = VK_NULL_HANDLE;
	VkFormat depthFormat = VK_FORMAT_D24_UNORM_S8_UINT;

	VkBuffer vertexBuffer = VK_NULL_HANDLE;
	VkDeviceMemory vertexMemory = VK_NULL_HANDLE;
	VkBuffer indexBuffer = VK_NULL_HANDLE;
	VkDeviceMemory indexMemory = VK_NULL_HANDLE;

	std::vector<SwapchainImage> images;

	XrTime predictedDisplayTime = 0;
	long long lastPredictedDisplayTimeNs = 0;
	bool hasRefreshRateExt = false;
	PFN_xrEnumerateDisplayRefreshRatesFB enumerateRefreshRates = nullptr;
	PFN_xrGetDisplayRefreshRateFB getRefreshRate = nullptr;
	PFN_xrRequestDisplayRefreshRateFB requestRefreshRate = nullptr;
	bool refreshRateRequestAttempted = false;
	int refreshRateRetryCount = 0;
	XrTime nextRefreshRateRetryTime = 0;
	float currentRefreshRateHz = kTargetDisplayRefreshRateHz;
	// Runtime-configurable target (vr_settings "RefreshRate"); the constant
	// above remains the safe default.
	float targetRefreshRateHz = kTargetDisplayRefreshRateHz;
	float elapsed = 0.0f;

	// XR_EXT_performance_settings supplies hints rather than hard clock locks.
	// Keep the requested menu value separate from the effective hint because
	// the extension deliberately has no API for clearing a hint in-place.
	bool hasPerformanceSettingsExt = false;
	PFN_xrPerfSettingsSetPerformanceLevelEXT setPerformanceLevel = nullptr;
	int requestedPerformanceMode = PERFORMANCE_MODE_SUSTAINED_HIGH;
	int activePerformanceMode = -1;
	// The headset-validated 125% profile holds 72 Hz with sustained CPU/GPU
	// hints. Keep both domains on the thermally sustainable public OpenXR level;
	// Boost remains an explicit short test rather than a shipping default.
	int requestedGpuPerformanceMode = PERFORMANCE_MODE_SUSTAINED_HIGH;
	int activeGpuPerformanceMode = -1;
	bool gpuPerformanceHintSucceededThisSession = false;
	bool cpuPerformanceHintSucceededThisSession = false;
	bool cpuBoostActive = false;
	bool boostThermallyBlocked = false;
	int boostReturnMode = PERFORMANCE_MODE_AUTO;
	XrTime boostExpiryDisplayTime = 0;
	long long boostExpiryMonotonicNs = 0;
	bool performanceAutoLogged = false;

	// This port runs game logic and rendering on the same dedicated thread.
	// XR_KHR_android_thread_settings lets the runtime identify that time-critical
	// CPU thread without the application forcing a Linux scheduling policy.
	bool hasAndroidThreadSettingsExt = false;
#ifdef __ANDROID__
	PFN_xrSetAndroidApplicationThreadKHR setAndroidApplicationThread = nullptr;
#endif
	uint32_t applicationMainThreadId = 0;
	bool applicationMainThreadRegistered = false;

	FrameRenderer frameRenderer = nullptr;
	bool headPoseTrackedForFrame = false;
	bool replayForwardViewActive = false;
	VkPhysicalDeviceFeatures enabledFeatures{};
	float maxSamplerAnisotropy = 1;
	bool theaterMode = true;
	XrMath::TheaterAnchor theaterAnchor;

	// XR_META_performance_metrics is the authoritative Quest-side app timing
	// source. Vulkan timestamps remain useful because they isolate this
	// backend's command buffer and validate the runtime GPU number.
	bool hasPerformanceMetricsExt = false;
	bool hasBdControllerExt = false;
	bool hasMetaTouchPlusExt = false;
	bool hasFbTouchProExt = false;
	bool hasHpMixedRealityExt = false;
	bool hasColorSpaceExt = false;
	bool hasLocalDimmingExt = false;
	bool isPicoRuntime = false;
	bool performanceMetricsEnabled = false;
	PFN_xrEnumerateColorSpacesFB enumerateColorSpaces = nullptr;
	PFN_xrSetColorSpaceFB setColorSpace = nullptr;
	PFN_xrEnumeratePerformanceMetricsCounterPathsMETA
		enumeratePerformanceCounterPaths = nullptr;
	PFN_xrSetPerformanceMetricsStateMETA
		setPerformanceMetricsState = nullptr;
	PFN_xrQueryPerformanceMetricsCounterMETA
		queryPerformanceCounter = nullptr;
	XrPath appCpuFrameTimePath = XR_NULL_PATH;
	XrPath appGpuFrameTimePath = XR_NULL_PATH;
	float appCpuFrameTimeMs = 0.0f;
	float appGpuFrameTimeMs = 0.0f;
	bool appCpuFrameTimeValid = false;
	bool appGpuFrameTimeValid = false;

	// Input: split into menu/shared (always synced), on_foot, and vehicle action sets.
	XrActionSet actionSet = XR_NULL_HANDLE;         // menu & shared (poses, haptics, menu, touch)
	XrActionSet onFootActionSet = XR_NULL_HANDLE;   // on_foot gameplay controls
	XrActionSet vehicleActionSet = XR_NULL_HANDLE;  // vehicle gameplay controls
	int inputContext = INPUT_CONTEXT_ON_FOOT;
	XrPath handPath[2] = { XR_NULL_PATH, XR_NULL_PATH };
	XrAction gripPoseAction = XR_NULL_HANDLE;
	XrAction aimPoseAction = XR_NULL_HANDLE;
	XrAction palmPoseAction = XR_NULL_HANDLE;
	XrSpace gripSpace[2] = { XR_NULL_HANDLE, XR_NULL_HANDLE };
	XrSpace aimSpace[2] = { XR_NULL_HANDLE, XR_NULL_HANDLE };
	XrSpace palmSpace[2] = { XR_NULL_HANDLE, XR_NULL_HANDLE };
	XrAction hapticAction = XR_NULL_HANDLE;
	XrAction hapticTriggerAction = XR_NULL_HANDLE;
	XrAction hapticThumbAction = XR_NULL_HANDLE;
	XrAction menuAction = XR_NULL_HANDLE;
	XrAction triggerTouchAction = XR_NULL_HANDLE;
	XrAction thumbstickTouchAction = XR_NULL_HANDLE;
	XrAction thumbrestTouchAction = XR_NULL_HANDLE;
	struct GameplayActions {
		XrAction thumbstick = XR_NULL_HANDLE;
		XrAction trigger = XR_NULL_HANDLE;
		XrAction squeeze = XR_NULL_HANDLE;
		XrAction squeezeForce = XR_NULL_HANDLE;
		XrAction trackpad = XR_NULL_HANDLE;
		XrAction trackpadForce = XR_NULL_HANDLE;
		XrAction trackpadTouch = XR_NULL_HANDLE;
		XrAction thumbClick = XR_NULL_HANDLE;
		XrAction a = XR_NULL_HANDLE;
		XrAction b = XR_NULL_HANDLE;
		XrAction x = XR_NULL_HANDLE;
		XrAction y = XR_NULL_HANDLE;
	};
	GameplayActions onFootActions;
	GameplayActions vehicleActions;
	char activeInteractionProfilePath[256] = {};
	char handProfilePath[2][256] = {};
	bool handIsHandOrSimpleFallback[2] = { false, false };
	bool sawFullControllerProfile = false;
	bool handTrackingInputEnabled = false;
	int detectedController = VrControllerProfiles::CONTROLLER_QUEST_TOUCH;
	bool detectedControllerKnown = false;
	ControllerInput input = {};
	bool inputSynced = false;
};

extern State g;

// ---------------------------------------------------------------------------
// Setup & Vulkan resource helpers (xr_vulkan_setup.cpp)
// ---------------------------------------------------------------------------

bool findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties, uint32_t *out);
bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                  VkMemoryPropertyFlags properties,
                  VkBuffer *buffer, VkDeviceMemory *memory);
bool uploadThroughHostBuffer(const void *data, VkDeviceSize size,
                             VkBufferUsageFlags usage,
                             VkBuffer *buffer, VkDeviceMemory *memory);
bool initialiseLoader(android_app *app);
bool applyAndroidThreadSettings(const char *reason);
bool createInstance(android_app *app);
bool createVulkan(void);
bool createSession(void);
bool createSwapchain(void);
bool createDepthBuffer(void);
bool createRenderPass(void);
bool createPipeline(void);
bool createSwapchainImageViews(void);
bool createPerImageBringupResources(void);
void refreshVisibilityMask(uint32_t eye);

// ---------------------------------------------------------------------------
// OpenXR action & pose input (xr_vulkan_input.cpp)
// ---------------------------------------------------------------------------

bool createActions(void);
void refreshActiveInteractionProfile(void);
void clearInput(void);
void syncInput(void);
void locateTrackedPose(XrSpace actionSpace, XrSpace baseSpace, XrTime time,
                       TrackedPose *out);
void locateControllerPoses(XrSpace baseSpace, XrTime time);

} // namespace detail
} // namespace xrvk
