#include "xr_session_internal.h"
#include "vulkan/vkvrs_pattern.h"
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
#include "DesktopMirror.h"
#endif
#include "android.h"

#ifdef __ANDROID__
#include <sys/system_properties.h>
#include <sys/syscall.h>
#endif
#include <math.h>
#include <cstdlib>
#include <cstring>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vector>

static const uint32_t kBringupVertSpv[] =
#include "bringup_vert.h"
;
static const uint32_t kBringupFragSpv[] =
#include "bringup_frag.h"
;

namespace xrvk {
namespace detail {
// ---------------------------------------------------------------------------
// Vulkan helpers
// ---------------------------------------------------------------------------

bool
findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties, uint32_t *out)
{
	VkPhysicalDeviceMemoryProperties memProps;
	vkGetPhysicalDeviceMemoryProperties(g.physicalDevice, &memProps);
	for(uint32_t i = 0; i < memProps.memoryTypeCount; i++){
		if((typeBits & (1u << i)) == 0)
			continue;
		if((memProps.memoryTypes[i].propertyFlags & properties) == properties){
			*out = i;
			return true;
		}
	}
	LOGE("no Vulkan memory type for bits %u properties %u", typeBits, properties);
	return false;
}

bool
createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
             VkMemoryPropertyFlags properties, VkBuffer *bufferOut,
             VkDeviceMemory *memoryOut)
{
	VkBufferCreateInfo bufferInfo = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
	bufferInfo.size = size;
	bufferInfo.usage = usage;
	bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	VK_CHECK(vkCreateBuffer(g.device, &bufferInfo, nullptr, bufferOut), "vkCreateBuffer");

	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(g.device, *bufferOut, &requirements);

	uint32_t typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits, properties, &typeIndex))
		return false;

	VkMemoryAllocateInfo allocInfo = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	VK_CHECK(vkAllocateMemory(g.device, &allocInfo, nullptr, memoryOut), "vkAllocateMemory");
	VK_CHECK(vkBindBufferMemory(g.device, *bufferOut, *memoryOut, 0), "vkBindBufferMemory");
	return true;
}

bool
uploadThroughHostBuffer(const void *data, VkDeviceSize size,
                        VkBufferUsageFlags usage, VkBuffer *bufferOut,
                        VkDeviceMemory *memoryOut)
{
	// The bring-up geometry is a few kilobytes and is written once. A
	// host-visible buffer avoids a staging copy and a transfer submission
	// before the device is even known to work.
	if(!createBuffer(size, usage,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 bufferOut, memoryOut))
		return false;
	void *mapped = nullptr;
	VK_CHECK(vkMapMemory(g.device, *memoryOut, 0, size, 0, &mapped), "vkMapMemory");
	memcpy(mapped, data, (size_t)size);
	vkUnmapMemory(g.device, *memoryOut);
	return true;
}

VkShaderModule
createShaderModule(const uint32_t *code, size_t byteSize)
{
	VkShaderModuleCreateInfo info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
	info.codeSize = byteSize;
	info.pCode = code;
	VkShaderModule module = VK_NULL_HANDLE;
	if(vkCreateShaderModule(g.device, &info, nullptr, &module) != VK_SUCCESS){
		LOGE("vkCreateShaderModule failed");
		return VK_NULL_HANDLE;
	}
	return module;
}

// ---------------------------------------------------------------------------
// OpenXR setup
// ---------------------------------------------------------------------------

bool
initialiseLoader(android_app *app)
{
#ifdef __ANDROID__
	PFN_xrInitializeLoaderKHR xrInitializeLoaderKHR = nullptr;
	XrResult result = xrGetInstanceProcAddr(
		XR_NULL_HANDLE, "xrInitializeLoaderKHR",
		(PFN_xrVoidFunction *)&xrInitializeLoaderKHR);
	if(XR_FAILED(result) || xrInitializeLoaderKHR == nullptr){
		LOGE("xrInitializeLoaderKHR unavailable: %d", (int)result);
		return false;
	}

	XrLoaderInitInfoAndroidKHR loaderInfo = { XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR };
	loaderInfo.applicationVM = app->activity->vm;
	loaderInfo.applicationContext = app->activity->clazz;
	XR_CHECK(xrInitializeLoaderKHR((const XrLoaderInitInfoBaseHeaderKHR *)&loaderInfo),
	         "xrInitializeLoaderKHR");
	return true;
#else
    return true;
#endif
}

bool
applyAndroidThreadSettings(const char *reason)
{
#ifdef __ANDROID__
	if(!g.hasAndroidThreadSettingsExt ||
	   g.setAndroidApplicationThread == nullptr ||
	   g.session == XR_NULL_HANDLE || g.applicationMainThreadId == 0)
		return false;

	const XrResult result = g.setAndroidApplicationThread(
		g.session, XR_ANDROID_THREAD_TYPE_APPLICATION_MAIN_KHR,
		g.applicationMainThreadId);
	g.applicationMainThreadRegistered = XR_SUCCEEDED(result);
	if(g.applicationMainThreadRegistered)
		LOGI("XR_KHR_android_thread_settings application-main tid=%u (%s): result=%d",
		     g.applicationMainThreadId, reason, (int)result);
	else
		LOGW("xrSetAndroidApplicationThreadKHR application-main tid=%u (%s) failed: %d",
		     g.applicationMainThreadId, reason, (int)result);
	return g.applicationMainThreadRegistered;
#else
    return false;
#endif
}

bool
createInstance(android_app *app)
{
	uint32_t extensionCount = 0;
	xrEnumerateInstanceExtensionProperties(nullptr, 0, &extensionCount, nullptr);
	std::vector<XrExtensionProperties> available(
		extensionCount, { XR_TYPE_EXTENSION_PROPERTIES });
	xrEnumerateInstanceExtensionProperties(nullptr, extensionCount,
	                                       &extensionCount, available.data());

	auto has = [&](const char *name){
		for(const XrExtensionProperties &e : available)
			if(strcmp(e.extensionName, name) == 0)
				return true;
		return false;
	};

	std::vector<const char *> enabled;
	if(!has(XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)){
		LOGE("runtime does not expose %s", XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME);
		return false;
	}
	enabled.push_back(XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME);
#ifdef __ANDROID__
	if(has(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME))
		enabled.push_back(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME);
#endif
	// Standalone Quest applications choose their own display frequency. The
	// Quest Link setting on the PC does not apply to this native process.
	g.hasRefreshRateExt = has(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
	if(g.hasRefreshRateExt)
		enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
	g.hasPerformanceMetricsExt =
		has(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
	if(g.hasPerformanceMetricsExt)
		enabled.push_back(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
	g.hasPerformanceSettingsExt =
		has(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
	if(g.hasPerformanceSettingsExt)
		enabled.push_back(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
	g.hasFoveationExt =
		has(XR_FB_FOVEATION_EXTENSION_NAME) &&
		has(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME) &&
		has(XR_FB_FOVEATION_VULKAN_EXTENSION_NAME) &&
		has(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME);
	if(g.hasFoveationExt){
		enabled.push_back(XR_FB_FOVEATION_EXTENSION_NAME);
		enabled.push_back(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME);
		enabled.push_back(XR_FB_FOVEATION_VULKAN_EXTENSION_NAME);
		enabled.push_back(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME);
		const bool exposesEyeTrackedFoveation = has(XR_META_FOVEATION_EYE_TRACKED_EXTENSION_NAME);
		if(exposesEyeTrackedFoveation &&
		   StandaloneDeviceProfile::CurrentAndroidAllowsMetaEyeTrackedFoveation()){
			g.hasEyeTrackedFoveationExt = true;
			enabled.push_back(XR_META_FOVEATION_EYE_TRACKED_EXTENSION_NAME);
			LOGI("OpenXR runtime exposes %s", XR_META_FOVEATION_EYE_TRACKED_EXTENSION_NAME);
		}else if(exposesEyeTrackedFoveation){
			g.hasEyeTrackedFoveationExt = false;
			LOGI("Skipping %s on Pico runtime (prevents XRRuntime crash in xrGetSystemProperties)",
			     XR_META_FOVEATION_EYE_TRACKED_EXTENSION_NAME);
		}
	}
	g.hasSpaceWarpExt = has(XR_FB_SPACE_WARP_EXTENSION_NAME);
	if(g.hasSpaceWarpExt)
		enabled.push_back(XR_FB_SPACE_WARP_EXTENSION_NAME);
	g.hasBdControllerExt = has(XR_BD_CONTROLLER_INTERACTION_EXTENSION_NAME);
	if(g.hasBdControllerExt)
		enabled.push_back(XR_BD_CONTROLLER_INTERACTION_EXTENSION_NAME);
	g.hasMetaTouchPlusExt = has(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
	if(g.hasMetaTouchPlusExt)
		enabled.push_back(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
	g.hasFbTouchProExt = has(XR_FB_TOUCH_CONTROLLER_PRO_EXTENSION_NAME);
	if(g.hasFbTouchProExt)
		enabled.push_back(XR_FB_TOUCH_CONTROLLER_PRO_EXTENSION_NAME);
	g.hasHpMixedRealityExt = has(XR_EXT_HP_MIXED_REALITY_CONTROLLER_EXTENSION_NAME);
	if(g.hasHpMixedRealityExt)
		enabled.push_back(XR_EXT_HP_MIXED_REALITY_CONTROLLER_EXTENSION_NAME);
	g.hasColorSpaceExt = has(XR_FB_COLOR_SPACE_EXTENSION_NAME);
	if(g.hasColorSpaceExt)
		enabled.push_back(XR_FB_COLOR_SPACE_EXTENSION_NAME);
	g.hasLocalDimmingExt = has(XR_META_LOCAL_DIMMING_EXTENSION_NAME);
	if(g.hasLocalDimmingExt)
		enabled.push_back(XR_META_LOCAL_DIMMING_EXTENSION_NAME);
	g.hasCompositionLayerSettingsExt = has(XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME);
	if(g.hasCompositionLayerSettingsExt)
		enabled.push_back(XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME);
	g.hasDepthLayerExt = has(XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME);
	if(g.hasDepthLayerExt)
		enabled.push_back(XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME);
	g.hasCylinderLayerExt = has(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
	if(g.hasCylinderLayerExt)
		enabled.push_back(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
	g.hasVisibilityMaskExt = has(XR_KHR_VISIBILITY_MASK_EXTENSION_NAME);
	if(g.hasVisibilityMaskExt)
		enabled.push_back(XR_KHR_VISIBILITY_MASK_EXTENSION_NAME);
	g.hasLocalFloorExt = has(XR_EXT_LOCAL_FLOOR_EXTENSION_NAME);
	if(g.hasLocalFloorExt)
		enabled.push_back(XR_EXT_LOCAL_FLOOR_EXTENSION_NAME);
	g.hasPalmPoseExt = has(XR_EXT_PALM_POSE_EXTENSION_NAME);
	if(g.hasPalmPoseExt)
		enabled.push_back(XR_EXT_PALM_POSE_EXTENSION_NAME);
	g.hasHapticPcmExt = has(XR_FB_HAPTIC_PCM_EXTENSION_NAME);
	if(g.hasHapticPcmExt)
		enabled.push_back(XR_FB_HAPTIC_PCM_EXTENSION_NAME);
	g.hasEyeGazeExt = has(XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
	if(g.hasEyeGazeExt)
		enabled.push_back(XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
	g.hasUserPresenceExt = has(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
	if(g.hasUserPresenceExt)
		enabled.push_back(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
	g.hasViveFocus3Ext = has(XR_HTC_VIVE_FOCUS3_CONTROLLER_INTERACTION_EXTENSION_NAME);
	if(g.hasViveFocus3Ext)
		enabled.push_back(XR_HTC_VIVE_FOCUS3_CONTROLLER_INTERACTION_EXTENSION_NAME);
#ifdef XR_KHR_GENERIC_CONTROLLER_EXTENSION_NAME
	g.hasGenericControllerExt = has(XR_KHR_GENERIC_CONTROLLER_EXTENSION_NAME);
	if(g.hasGenericControllerExt)
		enabled.push_back(XR_KHR_GENERIC_CONTROLLER_EXTENSION_NAME);
#endif
#ifdef __ANDROID__
	g.hasAndroidThreadSettingsExt =
		has(XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME);
	if(g.hasAndroidThreadSettingsExt)
		enabled.push_back(XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME);
	XrInstanceCreateInfoAndroidKHR androidInfo = { XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR };
	androidInfo.applicationVM = app->activity->vm;
	androidInfo.applicationActivity = app->activity->clazz;

#endif
	XrInstanceCreateInfo info = { XR_TYPE_INSTANCE_CREATE_INFO };
#ifdef __ANDROID__
	info.next = &androidInfo;
#endif
	info.enabledExtensionCount = (uint32_t)enabled.size();
	info.enabledExtensionNames = enabled.data();
#ifndef LIBERTYVR_VERSION_CODE
#define LIBERTYVR_VERSION_CODE 917
#endif
	strcpy(info.applicationInfo.applicationName, "Liberty City VR");
	info.applicationInfo.applicationVersion = LIBERTYVR_VERSION_CODE;
	strcpy(info.applicationInfo.engineName, "re3");
	info.applicationInfo.engineVersion = 1;
	info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 1, XR_VERSION_PATCH(XR_CURRENT_API_VERSION));

	XrInstance instance = XR_NULL_HANDLE;
	XrResult createResult = xrCreateInstance(&info, &instance);
	if(createResult == XR_ERROR_API_VERSION_UNSUPPORTED){
		LOGW("OpenXR 1.1 is unavailable; retrying with OpenXR 1.0");
		info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
		instance = XR_NULL_HANDLE;
		createResult = xrCreateInstance(&info, &instance);
	}
	XR_CHECK(createResult, "xrCreateInstance");
	g.instance = instance;
	const bool isOpenXr11 = XR_VERSION_MINOR(info.applicationInfo.apiVersion) >= 1;
	g.localFloorAllowed = isOpenXr11 || g.hasLocalFloorExt;
	g.palmPoseSupported = isOpenXr11 || g.hasPalmPoseExt;
	LOGI("OpenXR API selected: %u.%u (localFloor=%d palmPose=%d layerSettings=%d depthLayer=%d cylinder=%d visMask=%d hapticPcm=%d eyeGaze=%d presence=%d focus3=%d)",
	     (unsigned)XR_VERSION_MAJOR(info.applicationInfo.apiVersion),
	     (unsigned)XR_VERSION_MINOR(info.applicationInfo.apiVersion),
	     g.localFloorAllowed ? 1 : 0, g.palmPoseSupported ? 1 : 0,
	     g.hasCompositionLayerSettingsExt ? 1 : 0, g.hasDepthLayerExt ? 1 : 0,
	     g.hasCylinderLayerExt ? 1 : 0, g.hasVisibilityMaskExt ? 1 : 0,
	     g.hasHapticPcmExt ? 1 : 0, g.hasEyeGazeExt ? 1 : 0,
	     g.hasUserPresenceExt ? 1 : 0, g.hasViveFocus3Ext ? 1 : 0);
	if(g.hasFoveationExt){
		const XrResult createRes = xrGetInstanceProcAddr(
			g.instance, "xrCreateFoveationProfileFB",
			(PFN_xrVoidFunction *)&g.createFoveationProfile);
		const XrResult destroyRes = xrGetInstanceProcAddr(
			g.instance, "xrDestroyFoveationProfileFB",
			(PFN_xrVoidFunction *)&g.destroyFoveationProfile);
		const XrResult updateRes = xrGetInstanceProcAddr(
			g.instance, "xrUpdateSwapchainFB",
			(PFN_xrVoidFunction *)&g.updateSwapchain);
		if(XR_FAILED(createRes) || XR_FAILED(destroyRes) || XR_FAILED(updateRes) ||
		   !g.createFoveationProfile || !g.destroyFoveationProfile || !g.updateSwapchain){
			LOGW("XR_FB_foveation entry points unavailable; foveation disabled");
			g.hasFoveationExt = false;
			g.hasEyeTrackedFoveationExt = false;
			g.createFoveationProfile = nullptr;
			g.destroyFoveationProfile = nullptr;
			g.updateSwapchain = nullptr;
		}else{
			LOGI("XR_FB_foveation + XR_FB_foveation_vulkan enabled");
			if(g.hasEyeTrackedFoveationExt){
				if(XR_FAILED(xrGetInstanceProcAddr(
					g.instance, "xrGetFoveationEyeTrackedStateMETA",
					(PFN_xrVoidFunction *)&g.getFoveationEyeTrackedState)))
					g.getFoveationEyeTrackedState = nullptr;
			}
		}
	}
	if(g.hasVisibilityMaskExt){
		if(XR_FAILED(xrGetInstanceProcAddr(
			g.instance, "xrGetVisibilityMaskKHR",
			(PFN_xrVoidFunction *)&g.getVisibilityMaskFn)) ||
		   g.getVisibilityMaskFn == nullptr){
			LOGW("XR_KHR_visibility_mask entry point unavailable; disabling");
			g.hasVisibilityMaskExt = false;
			g.getVisibilityMaskFn = nullptr;
		}
	}
	if(g.hasHapticPcmExt){
		if(XR_FAILED(xrGetInstanceProcAddr(
			g.instance, "xrGetDeviceSampleRateFB",
			(PFN_xrVoidFunction *)&g.getDeviceSampleRate)))
			g.getDeviceSampleRate = nullptr;
	}
	if(g.hasColorSpaceExt){
		const XrResult enumRes = xrGetInstanceProcAddr(
			g.instance, "xrEnumerateColorSpacesFB",
			(PFN_xrVoidFunction *)&g.enumerateColorSpaces);
		const XrResult setRes = xrGetInstanceProcAddr(
			g.instance, "xrSetColorSpaceFB",
			(PFN_xrVoidFunction *)&g.setColorSpace);
		if(XR_FAILED(enumRes) || XR_FAILED(setRes) ||
		   !g.enumerateColorSpaces || !g.setColorSpace){
			LOGW("XR_FB_color_space entry points unavailable; skipping color space setup");
			g.hasColorSpaceExt = false;
			g.enumerateColorSpaces = nullptr;
			g.setColorSpace = nullptr;
		}
	}
	if(g.hasRefreshRateExt){
		const XrResult enumerateResult = xrGetInstanceProcAddr(
			g.instance, "xrEnumerateDisplayRefreshRatesFB",
			(PFN_xrVoidFunction *)&g.enumerateRefreshRates);
		const XrResult getResult = xrGetInstanceProcAddr(
			g.instance, "xrGetDisplayRefreshRateFB",
			(PFN_xrVoidFunction *)&g.getRefreshRate);
		const XrResult requestResult = xrGetInstanceProcAddr(
			g.instance, "xrRequestDisplayRefreshRateFB",
			(PFN_xrVoidFunction *)&g.requestRefreshRate);
		if(XR_FAILED(enumerateResult) || XR_FAILED(getResult) ||
		   XR_FAILED(requestResult) || g.enumerateRefreshRates == nullptr ||
		   g.getRefreshRate == nullptr || g.requestRefreshRate == nullptr){
			LOGE("XR_FB_display_refresh_rate functions unavailable: %d/%d/%d",
			     (int)enumerateResult, (int)getResult, (int)requestResult);
			g.hasRefreshRateExt = false;
		}
	}
	if(g.hasPerformanceSettingsExt){
		const XrResult result = xrGetInstanceProcAddr(
			g.instance, "xrPerfSettingsSetPerformanceLevelEXT",
			(PFN_xrVoidFunction *)&g.setPerformanceLevel);
		if(XR_FAILED(result) || g.setPerformanceLevel == nullptr){
			LOGE("XR_EXT_performance_settings entry point unavailable: %d",
			     (int)result);
			g.hasPerformanceSettingsExt = false;
			g.setPerformanceLevel = nullptr;
		}else
			LOGI("XR_EXT_performance_settings supported");
	}else
		LOGI("XR_EXT_performance_settings not supported; runtime controls clocks");
#ifdef __ANDROID__
	if(g.hasAndroidThreadSettingsExt){
		const XrResult result = xrGetInstanceProcAddr(
			g.instance, "xrSetAndroidApplicationThreadKHR",
			(PFN_xrVoidFunction *)&g.setAndroidApplicationThread);
		if(XR_FAILED(result) || g.setAndroidApplicationThread == nullptr){
			LOGW("XR_KHR_android_thread_settings entry point unavailable: %d",
			     (int)result);
			g.hasAndroidThreadSettingsExt = false;
			g.setAndroidApplicationThread = nullptr;
		}else
			LOGI("XR_KHR_android_thread_settings supported");
	}else
		LOGI("XR_KHR_android_thread_settings not supported");
#endif
	if(g.hasPerformanceMetricsExt){
		const XrResult enumerateResult = xrGetInstanceProcAddr(
			g.instance,
			"xrEnumeratePerformanceMetricsCounterPathsMETA",
			(PFN_xrVoidFunction *)&g.enumeratePerformanceCounterPaths);
		const XrResult setResult = xrGetInstanceProcAddr(
			g.instance, "xrSetPerformanceMetricsStateMETA",
			(PFN_xrVoidFunction *)&g.setPerformanceMetricsState);
		const XrResult queryResult = xrGetInstanceProcAddr(
			g.instance, "xrQueryPerformanceMetricsCounterMETA",
			(PFN_xrVoidFunction *)&g.queryPerformanceCounter);
		if(XR_FAILED(enumerateResult) || XR_FAILED(setResult) ||
		   XR_FAILED(queryResult) ||
		   g.enumeratePerformanceCounterPaths == nullptr ||
		   g.setPerformanceMetricsState == nullptr ||
		   g.queryPerformanceCounter == nullptr){
			LOGE("XR_META_performance_metrics functions unavailable: "
			     "%d/%d/%d", (int)enumerateResult, (int)setResult,
			     (int)queryResult);
			g.hasPerformanceMetricsExt = false;
		}else{
			uint32_t count = 0;
			if(XR_SUCCEEDED(g.enumeratePerformanceCounterPaths(
				g.instance, 0, &count, nullptr)) && count > 0){
				std::vector<XrPath> paths(count);
				if(XR_SUCCEEDED(g.enumeratePerformanceCounterPaths(
					g.instance, count, &count, paths.data()))){
					XrPath cpuCandidate = XR_NULL_PATH;
					XrPath gpuCandidate = XR_NULL_PATH;
					xrStringToPath(g.instance,
						"/perfmetrics_meta/app/cpu_frametime",
						&cpuCandidate);
					xrStringToPath(g.instance,
						"/perfmetrics_meta/app/gpu_frametime",
						&gpuCandidate);
					for(XrPath path : paths){
						if(path == cpuCandidate)
							g.appCpuFrameTimePath = path;
						if(path == gpuCandidate)
							g.appGpuFrameTimePath = path;
					}
				}
			}
			LOGI("XR_META performance metrics: CPU=%s GPU=%s",
			     g.appCpuFrameTimePath != XR_NULL_PATH ?
			     	"available" : "missing",
			     g.appGpuFrameTimePath != XR_NULL_PATH ?
			     	"available" : "missing");
		}
	}

	XrInstanceProperties properties = { XR_TYPE_INSTANCE_PROPERTIES };
	const char *runtimeName = "";
	if(XR_SUCCEEDED(xrGetInstanceProperties(g.instance, &properties))){
		runtimeName = properties.runtimeName;
		LOGI("OpenXR runtime: %s", properties.runtimeName);
	}
#ifdef __ANDROID__
	char manufacturer[128] = {};
	StandaloneDeviceProfile::ReadAndroidProp(
		"ro.product.manufacturer", manufacturer, sizeof(manufacturer));
	g.isPicoRuntime = StandaloneDeviceProfile::IsPicoRuntime(runtimeName, manufacturer);
#else
	g.isPicoRuntime = StandaloneDeviceProfile::IsPicoRuntime(runtimeName, nullptr);
#endif
	if(g.isPicoRuntime)
		LOGI("Detected Pico OpenXR runtime/device profile");
	if(g.hasHapticPcmExt && !StandaloneDeviceProfile::AllowsHapticPcmExtension(runtimeName)){
		LOGI("Disabling XR_FB_haptic_pcm on %s runtime (Monado/WiVRn IPC PCM framing bug); using standard vibration haptics",
		     runtimeName);
		g.hasHapticPcmExt = false;
		g.getDeviceSampleRate = nullptr;
	}
	return true;
}

bool
createVulkan(void)
{
	XrSystemGetInfo systemInfo = { XR_TYPE_SYSTEM_GET_INFO };
	systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
	XR_CHECK(xrGetSystem(g.instance, &systemInfo, &g.systemId), "xrGetSystem");

	const bool queryEyeTrackedFoveation = g.hasEyeTrackedFoveationExt && !g.isPicoRuntime;
	{
		XrSystemSpaceWarpPropertiesFB swProps = {
			XR_TYPE_SYSTEM_SPACE_WARP_PROPERTIES_FB };
		XrSystemFoveationEyeTrackedPropertiesMETA eyeFovProps = {
			XR_TYPE_SYSTEM_FOVEATION_EYE_TRACKED_PROPERTIES_META };
		XrSystemEyeGazeInteractionPropertiesEXT eyeGazeProps = {
			XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT };
		XrSystemUserPresencePropertiesEXT presenceProps = {
			XR_TYPE_SYSTEM_USER_PRESENCE_PROPERTIES_EXT };
		XrSystemProperties sysProps = { XR_TYPE_SYSTEM_PROPERTIES };
		void **sysNext = &sysProps.next;
		if(g.hasSpaceWarpExt){
			*sysNext = &swProps;
			sysNext = &swProps.next;
		}
		if(queryEyeTrackedFoveation){
			*sysNext = &eyeFovProps;
			sysNext = &eyeFovProps.next;
		}
		if(g.hasEyeGazeExt){
			*sysNext = &eyeGazeProps;
			sysNext = &eyeGazeProps.next;
		}
		if(g.hasUserPresenceExt){
			*sysNext = &presenceProps;
			sysNext = &presenceProps.next;
		}
		const XrResult propsRes = xrGetSystemProperties(g.instance, g.systemId, &sysProps);
		if(XR_SUCCEEDED(propsRes)){
			if(sysProps.graphicsProperties.maxLayerCount > 0)
				g.maxLayerCount = sysProps.graphicsProperties.maxLayerCount;
			strncpy(g.systemName, sysProps.systemName, sizeof(g.systemName) - 1);
			g.systemName[sizeof(g.systemName) - 1] = '\0';
			LOGI("OpenXR system '%s': maxLayerCount=%u", g.systemName, g.maxLayerCount);
		}
		if(g.hasSpaceWarpExt){
			if(XR_SUCCEEDED(propsRes) &&
			   swProps.recommendedMotionVectorImageRectWidth > 0 &&
			   swProps.recommendedMotionVectorImageRectHeight > 0){
				g.spaceWarpWidth = swProps.recommendedMotionVectorImageRectWidth;
				g.spaceWarpHeight = swProps.recommendedMotionVectorImageRectHeight;
				LOGI("XR_FB_space_warp recommended motion vector size: %ux%u",
				     g.spaceWarpWidth, g.spaceWarpHeight);
			}else{
				g.spaceWarpWidth = 384;
				g.spaceWarpHeight = 384;
			}
		}
		if(queryEyeTrackedFoveation){
			g.eyeTrackedFoveationSupported =
				XR_SUCCEEDED(propsRes) && eyeFovProps.supportsFoveationEyeTracked == XR_TRUE;
			LOGI("XR_META_foveation_eye_tracked system support: %s",
			     g.eyeTrackedFoveationSupported ? "YES" : "NO");
		}
		if(g.hasEyeGazeExt){
			g.eyeGazeSupported =
				XR_SUCCEEDED(propsRes) && eyeGazeProps.supportsEyeGazeInteraction == XR_TRUE;
			LOGI("XR_EXT_eye_gaze_interaction system support: %s",
			     g.eyeGazeSupported ? "YES" : "NO");
		}
		if(g.hasUserPresenceExt){
			g.userPresenceSupported =
				XR_SUCCEEDED(propsRes) && presenceProps.supportsUserPresence == XR_TRUE;
			LOGI("XR_EXT_user_presence system support: %s",
			     g.userPresenceSupported ? "YES" : "NO");
		}
	}

	PFN_xrGetVulkanGraphicsRequirements2KHR getRequirements = nullptr;
	PFN_xrCreateVulkanInstanceKHR createVulkanInstance = nullptr;
	PFN_xrGetVulkanGraphicsDevice2KHR getGraphicsDevice = nullptr;
	PFN_xrCreateVulkanDeviceKHR createVulkanDevice = nullptr;
	xrGetInstanceProcAddr(g.instance, "xrGetVulkanGraphicsRequirements2KHR",
	                      (PFN_xrVoidFunction *)&getRequirements);
	xrGetInstanceProcAddr(g.instance, "xrCreateVulkanInstanceKHR",
	                      (PFN_xrVoidFunction *)&createVulkanInstance);
	xrGetInstanceProcAddr(g.instance, "xrGetVulkanGraphicsDevice2KHR",
	                      (PFN_xrVoidFunction *)&getGraphicsDevice);
	xrGetInstanceProcAddr(g.instance, "xrCreateVulkanDeviceKHR",
	                      (PFN_xrVoidFunction *)&createVulkanDevice);
	if(getRequirements == nullptr || createVulkanInstance == nullptr ||
	   getGraphicsDevice == nullptr || createVulkanDevice == nullptr){
		LOGE("XR_KHR_vulkan_enable2 entry points missing");
		return false;
	}

	XrGraphicsRequirementsVulkan2KHR requirements = {
		XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR };
	XR_CHECK(getRequirements(g.instance, g.systemId, &requirements),
	         "xrGetVulkanGraphicsRequirements2KHR");
    if(!XrVulkanPolicy::supportsVulkan11(requirements.minApiVersionSupported,
            requirements.maxApiVersionSupported,VK_API_VERSION_1_1)){
        LOGE("runtime Vulkan API range does not include the required 1.1 baseline");
        return false;
    }

	// The runtime creates the VkInstance on our behalf so it can inject the
	// extensions it needs for swapchain sharing.
	VkApplicationInfo appInfo = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
	appInfo.pApplicationName = "Liberty City VR";
	appInfo.applicationVersion = VK_MAKE_VERSION(
		LIBERTYVR_VERSION_MAJOR, LIBERTYVR_VERSION_MINOR, LIBERTYVR_VERSION_PATCH);
	appInfo.pEngineName = "re3";
	appInfo.engineVersion = 1;
	appInfo.apiVersion = VK_API_VERSION_1_1;

	VkInstanceCreateInfo vkInstanceInfo = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
	vkInstanceInfo.pApplicationInfo = &appInfo;
	const char *validationLayerName = "VK_LAYER_KHRONOS_validation";
	const char *vkValidationEnv = std::getenv("LIBERTYVR_VK_VALIDATION");
	if(vkValidationEnv && vkValidationEnv[0] && std::strcmp(vkValidationEnv, "0") != 0){
		uint32_t layerCount = 0;
		if(vkEnumerateInstanceLayerProperties(&layerCount, nullptr) == VK_SUCCESS && layerCount > 0){
			std::vector<VkLayerProperties> layers(layerCount);
			if(vkEnumerateInstanceLayerProperties(&layerCount, layers.data()) == VK_SUCCESS){
				for(const auto &layer : layers){
					if(std::strcmp(layer.layerName, validationLayerName) == 0){
						vkInstanceInfo.enabledLayerCount = 1;
						vkInstanceInfo.ppEnabledLayerNames = &validationLayerName;
						LOGI("Vulkan validation layer enabled (%s)", validationLayerName);
						break;
					}
				}
			}
		}
		if(vkInstanceInfo.enabledLayerCount == 0)
			LOGI("LIBERTYVR_VK_VALIDATION requested, but %s is not installed", validationLayerName);
	}
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
    #ifdef LIBERTYVR_DESKTOP
    unsigned extensionCount=0;vkInstanceInfo.ppEnabledExtensionNames=Desktop::VulkanExtensions(extensionCount);vkInstanceInfo.enabledExtensionCount=extensionCount;
#else
    const char *surfaceExtensions[]={VK_KHR_SURFACE_EXTENSION_NAME,"VK_KHR_win32_surface"};
    vkInstanceInfo.enabledExtensionCount=2;vkInstanceInfo.ppEnabledExtensionNames=surfaceExtensions;
#endif
#endif

	XrVulkanInstanceCreateInfoKHR xrVkInstanceInfo = {
		XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR };
	xrVkInstanceInfo.systemId = g.systemId;
	xrVkInstanceInfo.pfnGetInstanceProcAddr = &vkGetInstanceProcAddr;
	xrVkInstanceInfo.vulkanCreateInfo = &vkInstanceInfo;

	VkResult vkResult = VK_SUCCESS;
	XR_CHECK(createVulkanInstance(g.instance, &xrVkInstanceInfo, &g.vkInstance, &vkResult),
	         "xrCreateVulkanInstanceKHR");
	VK_CHECK(vkResult, "vkCreateInstance (via OpenXR)");

	XrVulkanGraphicsDeviceGetInfoKHR deviceGetInfo = {
		XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR };
	deviceGetInfo.systemId = g.systemId;
	deviceGetInfo.vulkanInstance = g.vkInstance;
	XR_CHECK(getGraphicsDevice(g.instance, &deviceGetInfo, &g.physicalDevice),
	         "xrGetVulkanGraphicsDevice2KHR");

	VkPhysicalDeviceProperties physicalProperties;
	vkGetPhysicalDeviceProperties(g.physicalDevice, &physicalProperties);
    if(physicalProperties.apiVersion < VK_API_VERSION_1_1){
        LOGE("runtime-selected GPU does not support Vulkan 1.1"); return false;
    }
	LOGI("Vulkan device: %s (API %u.%u.%u)", physicalProperties.deviceName,
	     VK_VERSION_MAJOR(physicalProperties.apiVersion),
	     VK_VERSION_MINOR(physicalProperties.apiVersion),
	     VK_VERSION_PATCH(physicalProperties.apiVersion));

	uint32_t familyCount = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(g.physicalDevice, &familyCount, nullptr);
	std::vector<VkQueueFamilyProperties> families(familyCount);
	vkGetPhysicalDeviceQueueFamilyProperties(g.physicalDevice, &familyCount, families.data());
	bool foundFamily = false;
	g.hasDedicatedTransferQueue = false;
	g.transferQueueFamily = 0;
	for(uint32_t i = 0; i < familyCount; i++)
		if(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT){
			g.queueFamily = i;
			foundFamily = true;
			break;
		}
	if(!foundFamily){
		LOGE("no graphics queue family");
		return false;
	}
	// Discover an optional dedicated transfer-only queue family for async staging.
	for(uint32_t i = 0; i < familyCount; i++){
		if((families[i].queueFlags & VK_QUEUE_TRANSFER_BIT) &&
		   (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0 &&
		   (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) == 0 &&
		   families[i].queueCount > 0){
			g.transferQueueFamily = i;
			g.hasDedicatedTransferQueue = true;
			break;
		}
	}

	const float priority = 1.0f;
	VkDeviceQueueCreateInfo queueInfos[2] = {};
	uint32_t queueInfoCount = 1;
	queueInfos[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
	queueInfos[0].queueFamilyIndex = g.queueFamily;
	queueInfos[0].queueCount = 1;
	queueInfos[0].pQueuePriorities = &priority;
	if(g.hasDedicatedTransferQueue){
		queueInfos[1].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queueInfos[1].queueFamilyIndex = g.transferQueueFamily;
		queueInfos[1].queueCount = 1;
		queueInfos[1].pQueuePriorities = &priority;
		queueInfoCount = 2;
	}

	// Multiview is the load-bearing feature of this backend, so it is requested
	// explicitly rather than relying on it being enabled by default.
	VkPhysicalDeviceMultiviewFeatures multiviewFeatures = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES };
	VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdmFeatures = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT };
	VkPhysicalDeviceFragmentShadingRateFeaturesKHR vrsFeatures = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR };
	VkPhysicalDeviceDescriptorIndexingFeaturesEXT indexingFeatures = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT };
	bool hasFdmDeviceExt = false;
	bool hasRenderPass2Ext = false;
	bool hasVrsDeviceExt = false;
	bool hasIndexingDeviceExt = false;
	{
		uint32_t devExtCount = 0;
		vkEnumerateDeviceExtensionProperties(g.physicalDevice, nullptr, &devExtCount, nullptr);
		std::vector<VkExtensionProperties> devExts(devExtCount);
		if(devExtCount > 0)
			vkEnumerateDeviceExtensionProperties(g.physicalDevice, nullptr, &devExtCount, devExts.data());
		for(const VkExtensionProperties &ext : devExts){
			if(g.hasFoveationExt &&
			   strcmp(ext.extensionName, VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME) == 0)
				hasFdmDeviceExt = true;
			if(strcmp(ext.extensionName, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME) == 0)
				hasRenderPass2Ext = true;
			if(strcmp(ext.extensionName, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME) == 0)
				hasVrsDeviceExt = true;
			if(strcmp(ext.extensionName, VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME) == 0)
				hasIndexingDeviceExt = true;
		}
	}
    VkPhysicalDeviceFeatures2 supported = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    supported.pNext = &multiviewFeatures;
	void **nextFeaturePtr = &multiviewFeatures.pNext;
	if(hasFdmDeviceExt){
		*nextFeaturePtr = &fdmFeatures;
		nextFeaturePtr = &fdmFeatures.pNext;
	}
	if(hasRenderPass2Ext && hasVrsDeviceExt){
		*nextFeaturePtr = &vrsFeatures;
		nextFeaturePtr = &vrsFeatures.pNext;
	}
	if(hasIndexingDeviceExt){
		*nextFeaturePtr = &indexingFeatures;
		nextFeaturePtr = &indexingFeatures.pNext;
	}
    vkGetPhysicalDeviceFeatures2(g.physicalDevice,&supported);
    if(!multiviewFeatures.multiview){ LOGE("stereo multiview is required by the shared renderer"); return false; }
    multiviewFeatures.multiviewGeometryShader = VK_FALSE;
    multiviewFeatures.multiviewTessellationShader = VK_FALSE;
	multiviewFeatures.multiview = VK_TRUE;
	multiviewFeatures.pNext = nullptr;
	void **enableNextPtr = &multiviewFeatures.pNext;
	g.fragmentDensityMapEnabled = hasFdmDeviceExt &&
		fdmFeatures.fragmentDensityMap == VK_TRUE &&
		fdmFeatures.fragmentDensityMapNonSubsampledImages == VK_TRUE;
	g.fragmentDensityMapDynamicEnabled = false;
	if(g.fragmentDensityMapEnabled){
		const bool wantDynamicFdm =
			g.eyeTrackedFoveationSupported &&
			fdmFeatures.fragmentDensityMapDynamic == VK_TRUE;
		fdmFeatures.pNext = nullptr;
		fdmFeatures.fragmentDensityMap = VK_TRUE;
		fdmFeatures.fragmentDensityMapDynamic = wantDynamicFdm ? VK_TRUE : VK_FALSE;
		fdmFeatures.fragmentDensityMapNonSubsampledImages = VK_TRUE;
		g.fragmentDensityMapDynamicEnabled = wantDynamicFdm;
		*enableNextPtr = &fdmFeatures;
		enableNextPtr = &fdmFeatures.pNext;
		LOGI("VK_EXT_fragment_density_map (non-subsampled, dynamic=%d) enabled for OpenXR foveation",
		     wantDynamicFdm ? 1 : 0);
	}
	g.fragmentShadingRateEnabled = false;
	g.vrsLayered = false;
	if(!g.fragmentDensityMapEnabled && hasRenderPass2Ext && hasVrsDeviceExt &&
	   vrsFeatures.attachmentFragmentShadingRate == VK_TRUE){
		VkPhysicalDeviceFragmentShadingRatePropertiesKHR vrsProps = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR };
		VkPhysicalDeviceProperties2 props2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
		props2.pNext = &vrsProps;
		vkGetPhysicalDeviceProperties2(g.physicalDevice, &props2);
		rw::vulkan::vrs::chooseTexelSize(
			vrsProps.minFragmentShadingRateAttachmentTexelSize.width,
			vrsProps.minFragmentShadingRateAttachmentTexelSize.height,
			vrsProps.maxFragmentShadingRateAttachmentTexelSize.width,
			vrsProps.maxFragmentShadingRateAttachmentTexelSize.height,
			&g.vrsTexelWidth, &g.vrsTexelHeight);
		VkPhysicalDeviceFragmentShadingRateFeaturesKHR enabledVrs = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR };
		enabledVrs.attachmentFragmentShadingRate = VK_TRUE;
		vrsFeatures = enabledVrs;
		*enableNextPtr = &vrsFeatures;
		enableNextPtr = &vrsFeatures.pNext;
		g.fragmentShadingRateEnabled = true;
		g.vrsLayered = vrsProps.layeredShadingRateAttachments == VK_TRUE;
		LOGI("VK_KHR_fragment_shading_rate enabled for PCVR VRS foveation (texel=%ux%u, layered=%d)",
		     g.vrsTexelWidth, g.vrsTexelHeight, g.vrsLayered ? 1 : 0);
	}
	g.bindlessTexturesEnabled = false;
	if(hasIndexingDeviceExt &&
	   indexingFeatures.shaderSampledImageArrayNonUniformIndexing == VK_TRUE &&
	   indexingFeatures.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE &&
	   indexingFeatures.descriptorBindingPartiallyBound == VK_TRUE &&
	   indexingFeatures.runtimeDescriptorArray == VK_TRUE){
		VkPhysicalDeviceDescriptorIndexingPropertiesEXT idxProps = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES_EXT };
		VkPhysicalDeviceProperties2 props2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
		props2.pNext = &idxProps;
		vkGetPhysicalDeviceProperties2(g.physicalDevice, &props2);
		if(idxProps.maxDescriptorSetUpdateAfterBindSampledImages >= 4096){
			VkPhysicalDeviceDescriptorIndexingFeaturesEXT enabledIndexing = {
				VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT };
			enabledIndexing.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
			enabledIndexing.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
			enabledIndexing.descriptorBindingPartiallyBound = VK_TRUE;
			enabledIndexing.runtimeDescriptorArray = VK_TRUE;
			indexingFeatures = enabledIndexing;
			*enableNextPtr = &indexingFeatures;
			enableNextPtr = &indexingFeatures.pNext;
			g.bindlessTexturesEnabled = true;
			LOGI("VK_EXT_descriptor_indexing enabled (maxUpdateAfterBindSampledImages=%u)",
			     idxProps.maxDescriptorSetUpdateAfterBindSampledImages);
		}
	}

	VkPhysicalDeviceFeatures deviceFeatures = {};
	VkPhysicalDeviceFeatures availableFeatures = {};
	vkGetPhysicalDeviceFeatures(g.physicalDevice, &availableFeatures);
	deviceFeatures.fragmentStoresAndAtomics =
		availableFeatures.fragmentStoresAndAtomics;
	g.fragmentStoresAndAtomicsEnabled =
		deviceFeatures.fragmentStoresAndAtomics != VK_FALSE;
	deviceFeatures = XrVulkanPolicy::optionalFeatures(availableFeatures);
	g.maxSamplerAnisotropy = physicalProperties.limits.maxSamplerAnisotropy;
	if(MatchedProfile::active){
		auto flag=[&](const char *key,VkBool32 available){ return MatchedProfile::requested.at(key)!=0 && available ? VK_TRUE : VK_FALSE; };
		deviceFeatures.samplerAnisotropy=flag("anisotropy",availableFeatures.samplerAnisotropy);
		deviceFeatures.fragmentStoresAndAtomics=flag("atomics",availableFeatures.fragmentStoresAndAtomics);
		deviceFeatures.textureCompressionBC=flag("bc",availableFeatures.textureCompressionBC);
		deviceFeatures.textureCompressionASTC_LDR=flag("astc",availableFeatures.textureCompressionASTC_LDR);
		deviceFeatures.textureCompressionETC2=flag("etc2",availableFeatures.textureCompressionETC2);
		if(deviceFeatures.samplerAnisotropy!=MatchedProfile::requested.at("anisotropy") ||
		   deviceFeatures.fragmentStoresAndAtomics!=MatchedProfile::requested.at("atomics")){
			LOGE("Quest profile requires unavailable Vulkan features"); return false;
		}
		g.maxSamplerAnisotropy=std::min(g.maxSamplerAnisotropy,float(MatchedProfile::requested.at("max_anisotropy")));
		const unsigned samples=unsigned(MatchedProfile::requested.at("setting_MsaaSamples"));
		if(!(physicalProperties.limits.framebufferColorSampleCounts & physicalProperties.limits.framebufferDepthSampleCounts & samples)){
			LOGE("Quest profile MSAA unavailable"); return false;
		}
	}
	g.enabledFeatures=deviceFeatures;
	g.fragmentStoresAndAtomicsEnabled=deviceFeatures.fragmentStoresAndAtomics!=VK_FALSE;

	VkDeviceCreateInfo deviceInfo = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
	deviceInfo.pNext = &multiviewFeatures;
	deviceInfo.queueCreateInfoCount = queueInfoCount;
	deviceInfo.pQueueCreateInfos = queueInfos;
	deviceInfo.pEnabledFeatures = &deviceFeatures;
	std::vector<const char *> deviceExtensions;
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
    deviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
#endif
	if(g.fragmentDensityMapEnabled)
		deviceExtensions.push_back(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME);
	if(g.fragmentShadingRateEnabled){
		deviceExtensions.push_back(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
		deviceExtensions.push_back(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
	}
	if(g.bindlessTexturesEnabled)
		deviceExtensions.push_back(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME);
	deviceInfo.enabledExtensionCount = (uint32_t)deviceExtensions.size();
	deviceInfo.ppEnabledExtensionNames = deviceExtensions.empty() ? nullptr : deviceExtensions.data();

	XrVulkanDeviceCreateInfoKHR xrDeviceInfo = { XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR };
	xrDeviceInfo.systemId = g.systemId;
	xrDeviceInfo.pfnGetInstanceProcAddr = &vkGetInstanceProcAddr;
	xrDeviceInfo.vulkanPhysicalDevice = g.physicalDevice;
	xrDeviceInfo.vulkanCreateInfo = &deviceInfo;

	XR_CHECK(createVulkanDevice(g.instance, &xrDeviceInfo, &g.device, &vkResult),
	         "xrCreateVulkanDeviceKHR");
	VK_CHECK(vkResult, "vkCreateDevice (via OpenXR)");

	vkGetDeviceQueue(g.device, g.queueFamily, 0, &g.queue);
	if(g.hasDedicatedTransferQueue){
		vkGetDeviceQueue(g.device, g.transferQueueFamily, 0, &g.transferQueue);
		LOGI("Vulkan dedicated transfer queue enabled (family %u)", g.transferQueueFamily);
	}else{
		g.transferQueueFamily = g.queueFamily;
		g.transferQueue = g.queue;
	}
	return true;
}

bool
createSession(void)
{
	XrGraphicsBindingVulkan2KHR binding = { XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
	binding.instance = g.vkInstance;
	binding.physicalDevice = g.physicalDevice;
	binding.device = g.device;
	binding.queueFamilyIndex = g.queueFamily;
	binding.queueIndex = 0;

	XrSessionCreateInfo info = { XR_TYPE_SESSION_CREATE_INFO };
	info.next = &binding;
	info.systemId = g.systemId;
	XR_CHECK(xrCreateSession(g.instance, &info, &g.session), "xrCreateSession");
	// The specification only requires a valid session. Register immediately so
	// the runtime knows which CPU thread is critical while game resources are
	// initialised, then reassert at READY/FOCUSED for runtimes which reset
	// scheduling attributes across lifecycle transitions.
	applyAndroidThreadSettings("session created");
	if(g.hasColorSpaceExt &&
	   g.enumerateColorSpaces && g.setColorSpace){
		uint32_t csCount = 0;
		if(XR_SUCCEEDED(g.enumerateColorSpaces(g.session, 0, &csCount, nullptr)) &&
		   csCount > 0){
			std::vector<XrColorSpaceFB> colorSpaces(csCount);
			if(XR_SUCCEEDED(g.enumerateColorSpaces(
				g.session, csCount, &csCount, colorSpaces.data()))){
				XrColorSpaceFB chosenColorSpace = XR_COLOR_SPACE_MAX_ENUM_FB;
				for(uint32_t i = 0; i < csCount; i++){
					if(colorSpaces[i] == XR_COLOR_SPACE_REC709_FB){
						chosenColorSpace = XR_COLOR_SPACE_REC709_FB;
						break;
					}
					if(colorSpaces[i] == XR_COLOR_SPACE_QUEST_FB &&
					   chosenColorSpace == XR_COLOR_SPACE_MAX_ENUM_FB){
						chosenColorSpace = XR_COLOR_SPACE_QUEST_FB;
					}
				}
				if(chosenColorSpace != XR_COLOR_SPACE_MAX_ENUM_FB){
					const XrResult setRes = g.setColorSpace(g.session, chosenColorSpace);
					LOGI("XR_FB_color_space set to %d -> %d",
					     (int)chosenColorSpace, (int)setRes);
				}else{
					LOGW("XR_FB_color_space did not expose REC709 or QUEST (%u entries)",
					     csCount);
				}
			}
		}
	}
	// Thermal blocks and effective hints belong to one OpenXR session. A new
	// session starts from runtime policy again while retaining the requested
	// menu mode so READY can apply it.
	g.activePerformanceMode = -1;
	g.activeGpuPerformanceMode = -1;
	g.cpuPerformanceHintSucceededThisSession = false;
	g.gpuPerformanceHintSucceededThisSession = false;
	g.cpuBoostActive = false;
	g.boostThermallyBlocked = false;
	g.boostExpiryDisplayTime = 0;
	g.boostExpiryMonotonicNs = 0;
	g.performanceAutoLogged = false;

	// Prefer LOCAL_FLOOR (OpenXR 1.1 core or XR_EXT_local_floor) so both
	// standing and stationary/seated boundaries preserve true floor height;
	// fall back to STAGE and finally LOCAL.
	uint32_t spaceCount = 0;
	xrEnumerateReferenceSpaces(g.session, 0, &spaceCount, nullptr);
	std::vector<XrReferenceSpaceType> spaces(spaceCount);
	xrEnumerateReferenceSpaces(g.session, spaceCount, &spaceCount, spaces.data());
	const XrReferenceSpaceType chosen = XrPolicy::selectPrimaryReferenceSpace(
		spaces.data(), spaces.size(), g.localFloorAllowed);
	g.primarySpaceType = chosen;

	XrReferenceSpaceCreateInfo spaceInfo = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
	spaceInfo.referenceSpaceType = chosen;
	spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
	XR_CHECK(xrCreateReferenceSpace(g.session, &spaceInfo, &g.space),
	         "xrCreateReferenceSpace");

	// Always create LOCAL as well. If STAGE/LOCAL_FLOOR turns out not to be
	// tracking, locating views in it yields no valid position, and rendering
	// would be skipped without LOCAL fallback.
	XrReferenceSpaceCreateInfo localInfo = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
	localInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
	localInfo.poseInReferenceSpace.orientation.w = 1.0f;
	if(XR_FAILED(xrCreateReferenceSpace(g.session, &localInfo, &g.localSpace)))
		g.localSpace = XR_NULL_HANDLE;

	// VIEW space carries the head-locked quad layers (the desktop's debug
	// overlay and VR menu attach to gViewSpace the same way).
	XrReferenceSpaceCreateInfo viewInfo = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
	viewInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
	viewInfo.poseInReferenceSpace.orientation.w = 1.0f;
	if(XR_FAILED(xrCreateReferenceSpace(g.session, &viewInfo, &g.viewSpace)))
		g.viewSpace = XR_NULL_HANDLE;

	LOGI("reference space: %s (local fallback %s)",
	     XrPolicy::referenceSpaceName(chosen),
	     g.localSpace != XR_NULL_HANDLE ? "available" : "unavailable");
	if(g.hasVisibilityMaskExt && g.getVisibilityMaskFn != nullptr){
		refreshVisibilityMask(0);
		refreshVisibilityMask(1);
	}
	return true;
}

void
refreshVisibilityMask(uint32_t eye)
{
	if(eye >= 2 || !g.hasVisibilityMaskExt || !g.getVisibilityMaskFn ||
	   g.session == XR_NULL_HANDLE)
		return;
	XrVisibilityMaskKHR mask = { XR_TYPE_VISIBILITY_MASK_KHR };
	if(XR_FAILED(g.getVisibilityMaskFn(
		g.session, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, eye,
		XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR, &mask)) ||
	   mask.vertexCountOutput == 0 || mask.indexCountOutput == 0){
		g.visibilityMaskVertices[eye].clear();
		g.visibilityMaskIndices[eye].clear();
		g.visibilityMaskGeneration++;
		return;
	}
	std::vector<XrVector2f> verts(mask.vertexCountOutput);
	std::vector<uint32_t> indices(mask.indexCountOutput);
	mask.vertexCapacityInput = mask.vertexCountOutput;
	mask.vertices = verts.data();
	mask.indexCapacityInput = mask.indexCountOutput;
	mask.indices = indices.data();
	if(XR_FAILED(g.getVisibilityMaskFn(
		g.session, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, eye,
		XR_VISIBILITY_MASK_TYPE_HIDDEN_TRIANGLE_MESH_KHR, &mask))){
		g.visibilityMaskVertices[eye].clear();
		g.visibilityMaskIndices[eye].clear();
		g.visibilityMaskGeneration++;
		return;
	}
	g.visibilityMaskVertices[eye].resize((size_t)mask.vertexCountOutput * 2u);
	for(uint32_t i = 0; i < mask.vertexCountOutput; ++i){
		g.visibilityMaskVertices[eye][i * 2u + 0u] = verts[i].x;
		g.visibilityMaskVertices[eye][i * 2u + 1u] = verts[i].y;
	}
	g.visibilityMaskIndices[eye].assign(indices.begin(), indices.begin() + mask.indexCountOutput);
	g.visibilityMaskGeneration++;
	LOGI("XR_KHR_visibility_mask eye %u: %u vertices, %u indices",
	     eye, mask.vertexCountOutput, mask.indexCountOutput);
}


bool
createSwapchain(void)
{
	uint32_t viewCount = 0;
	XR_CHECK(xrEnumerateViewConfigurationViews(
	             g.instance, g.systemId,
	             XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCount, nullptr),
	         "xrEnumerateViewConfigurationViews");
	if(viewCount != 2){
		LOGE("expected a stereo view configuration, got %u views", viewCount);
		return false;
	}
	for(uint32_t i = 0; i < 2; i++)
		g.viewConfigs[i] = { XR_TYPE_VIEW_CONFIGURATION_VIEW };
	XR_CHECK(xrEnumerateViewConfigurationViews(
	             g.instance, g.systemId,
	             XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &viewCount, g.viewConfigs),
	         "xrEnumerateViewConfigurationViews");

	char settingsPath[512];
	snprintf(settingsPath, sizeof(settingsPath), "%s/vr_settings.ini",
		platform::configurationRoot());
	// Apply the tested Quest baseline once when upgrading an older settings
	// file. The version marker is written last, so a partial write retries on
	// the next launch. After migration every menu option remains user-editable.
	const int baselineVersion = (int)GetPrivateProfileIntA(
		"VR", "QuestBaselineProfileVersion", 0, settingsPath);
	if(baselineVersion < 1){
		struct BaselineSetting { const char *key; const char *value; };
		const bool pico4OrQuest2 = StandaloneDeviceProfile::IsCurrentAndroidPico4OrQuest2();
		static const BaselineSetting defaultSettings[] = {
			{ "RenderScalePercent", "100" },
			{ "Sgsr2Mode", "0" },
			{ "CpuPerformanceMode", "1" },
			{ "GpuPerformanceMode", "1" },
			{ "OcclusionCulling", "1" },
			{ "OcclusionCullingModeV2", "2" },
			{ "PhysicsDirectorMode", "3" },
			{ "PhysicsDirectorPreset", "0" },
			{ "VehicleVisualBudgetMode", "0" }
		};
		static const BaselineSetting pico4OrQuest2Settings[] = {
			{ "RenderScalePercent", "100" },
			{ "Sgsr2Mode", "0" },
			{ "MsaaSamples", "1" },
			{ "AntiAliasing", "0" },
			{ "GenerateMipmaps", "0" },
			{ "Ps2AlphaTest", "0" },
			{ "FoliageSoftness", "0" },
			{ "ColorFilter", "1" },
			{ "ShowProfiler", "0" },
			{ "CpuPerformanceMode", "1" },
			{ "GpuPerformanceMode", "1" },
			{ "ShadowsEnabled", "1" },
			{ "DynamicLights", "0" },
			{ "OcclusionCulling", "1" },
			{ "OcclusionCullingModeV2", "3" },
			{ "ActivePerformanceProfiling", "0" },
			{ "DistanceFog", "1" },
			{ "PendingDrawDistanceBaseline", "140" },
			{ "FoveationLevel", "2" },
			{ "SpaceWarp", "0" },
			{ "WorldLodMode", "3" },
			{ "LodFadeTransitions", "0" },
			{ "FxaaIntegerStencil", "1" },
			{ "OpaqueWorldAlphaFastPath", "1" },
			{ "MaskedAlphaPassSkip", "1" },
			{ "ClassicFoliageCutout", "1" },
			{ "OpaqueMeshBatch", "1" },
			{ "StaticInstances", "1" },
			{ "StaticSubmissionCache", "1" },
			{ "StaticMeshCull", "1" },
			{ "StaticArrayBatch", "1" },
			{ "CrossArrayBatch", "1" },
			{ "WorldBackface", "1" },
			{ "WorldOcclusion", "1" },
			{ "OpaqueOrderExperiment", "1" },
			{ "PhysicsDirectorMode", "3" },
			{ "PhysicsDirectorPreset", "0" },
			{ "VehicleVisualBudgetMode", "0" }
		};
		const BaselineSetting *settings = pico4OrQuest2 ? pico4OrQuest2Settings : defaultSettings;
		const size_t settingCount = pico4OrQuest2
			? sizeof(pico4OrQuest2Settings)/sizeof(pico4OrQuest2Settings[0])
			: sizeof(defaultSettings)/sizeof(defaultSettings[0]);
		bool migrated = true;
		for(size_t i = 0; i < settingCount; i++)
			migrated = WritePrivateProfileStringA("VR", settings[i].key,
				settings[i].value, settingsPath) && migrated;
		if(migrated)
			migrated = WritePrivateProfileStringA("VR",
				"QuestBaselineProfileVersion", "1", settingsPath);
		LOGI("Quest baseline profile migration (%s): version=%d result=%s path=%s",
		     pico4OrQuest2 ? "Pico4/Quest2" : "Default",
		     baselineVersion, migrated ? "applied" : "FAILED", settingsPath);
	}
	// 0.5.4 moves the baseline down to native resolution. The old 125%
	// left nothing for the effects added since, and a settings file
	// written by an earlier build still carries it. Only the scale is
	// rewritten; the rest of the page stays as the player set it.
	if(baselineVersion < 2){
		const bool rescaled =
			WritePrivateProfileStringA("VR", "RenderScalePercent",
				"100", settingsPath) &&
			WritePrivateProfileStringA("VR",
				"QuestBaselineProfileVersion", "2", settingsPath);
		LOGI("Quest render scale baseline reset to 100%%: result=%s",
		     rescaled ? "applied" : "FAILED");
	}
#ifdef __ANDROID__
	{
		const int defaultHz = StandaloneDeviceProfile::CurrentAndroidDefaultRefreshRateHz();
		int savedHz = (int)GetPrivateProfileIntA("VR", "RefreshRate", defaultHz, settingsPath);
		if(savedHz < 60) savedHz = 60;
		else if(savedHz > 144) savedHz = 144;
		g.targetRefreshRateHz = (float)savedHz;
	}
#endif
	int renderScalePercent = (int)GetPrivateProfileIntA(
		"VR", "RenderScalePercent", 100, settingsPath);
	constexpr int presetCount = sizeof(kRenderScalePresets)/sizeof(kRenderScalePresets[0]);
	if(renderScalePercent < kRenderScalePresets[0])
		renderScalePercent = kRenderScalePresets[0];
	else if(renderScalePercent > kRenderScalePresets[presetCount-1])
		renderScalePercent = kRenderScalePresets[presetCount-1];
	const uint32_t recommendedWidth =
		g.viewConfigs[0].recommendedImageRectWidth;
	const uint32_t recommendedHeight =
		g.viewConfigs[0].recommendedImageRectHeight;
	const uint32_t maxWidth = g.viewConfigs[0].maxImageRectWidth;
	const uint32_t maxHeight = g.viewConfigs[0].maxImageRectHeight;
	g.renderScaleRequestedPercent = renderScalePercent;
	g.renderScaleRecommendedWidth = recommendedWidth;
	g.renderScaleRecommendedHeight = recommendedHeight;
	g.renderScaleRuntimeMaxWidth = maxWidth;
	g.renderScaleRuntimeMaxHeight = maxHeight;
	g.renderScaleSelectedPresetPercent = 0;
	g.renderScaleEffectivePercent = 0.0f;
	g.renderScaleFallbackReason = RENDER_SCALE_FALLBACK_NONE;
	g.previousRenderScaleFallbackRequestedPercent =
		(int)GetPrivateProfileIntA("VR", "RenderScaleLastFallbackRequest",
			0, settingsPath);
	g.previousRenderScaleFallbackPercent =
		(int)GetPrivateProfileIntA("VR", "RenderScaleLastFallbackPercent",
			0, settingsPath);
	g.previousRenderScaleFallbackReason =
		(int)GetPrivateProfileIntA("VR", "RenderScaleLastFallbackReason",
			RENDER_SCALE_FALLBACK_NONE, settingsPath);
	if(recommendedWidth == 0 || recommendedHeight == 0 ||
	   maxWidth < recommendedWidth || maxHeight < recommendedHeight){
		LOGE("invalid OpenXR render extents: recommended %ux%u, max %ux%u",
		     recommendedWidth, recommendedHeight, maxWidth, maxHeight);
		return false;
	}
	LOGI("render scale requested: %d%% (recommended %ux%u, runtime max %ux%u)",
		renderScalePercent, recommendedWidth, recommendedHeight,
		maxWidth, maxHeight);

	uint32_t formatCount = 0;
	xrEnumerateSwapchainFormats(g.session, 0, &formatCount, nullptr);
	std::vector<int64_t> formats(formatCount);
	xrEnumerateSwapchainFormats(g.session, formatCount, &formatCount, formats.data());

	// Preserve the established Android path. Windows runtimes interpret UNORM
	// swapchains as linear, so encoded game colours need an sRGB swapchain
	// with a mutable UNORM attachment view (no second encoding on write).
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	g.swapchainFormat = LegacyColour::selectSrgb(formats.data(), formats.size());
	g.attachmentFormat = LegacyColour::attachmentFormat((VkFormat)g.swapchainFormat);
#else
	g.swapchainFormat = 0;
	if(g.isPicoRuntime){
		// Pico(XRT) treats swapchain colour bytes as sRGB when submitted with an
		// SRGB swapchain format and applies UNORM->sRGB double-encoding or
		// brightness flicker otherwise. Select SRGB with a mutable UNORM
		// attachment view, falling back to UNORM if unavailable.
		g.swapchainFormat = LegacyColour::selectSrgb(formats.data(), formats.size());
		g.attachmentFormat = LegacyColour::attachmentFormat((VkFormat)g.swapchainFormat);
	}
	if(g.swapchainFormat == 0){
		// UNORM before SRGB on purpose. The game writes colours that are already
		// sRGB-encoded, so an sRGB attachment would encode them a second time and
		// wash the whole image out. With UNORM the bytes reach the compositor
		// exactly as the game produced them.
		const int64_t preferred[] = {
			VK_FORMAT_R8G8B8A8_UNORM,
			VK_FORMAT_B8G8R8A8_UNORM,
			VK_FORMAT_R8G8B8A8_SRGB,
			VK_FORMAT_B8G8R8A8_SRGB,
		};
		for(int64_t want : preferred){
			for(int64_t have : formats)
				if(have == want){
					g.swapchainFormat = want;
					break;
				}
			if(g.swapchainFormat != 0)
				break;
		}
		g.attachmentFormat = (VkFormat)g.swapchainFormat;
	}
#endif
	if(g.swapchainFormat == 0){
		LOGE("no supported swapchain format");
		return false;
	}

	// One swapchain with two array layers, not two swapchains. Multiview reads
	// gl_ViewIndex to pick the layer, so both eyes come out of a single pass.
	XrSwapchainCreateInfo info = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
	XrSwapchainCreateInfoFoveationFB foveationCreateInfo = {
		XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB };
	if(g.hasFoveationExt && g.fragmentDensityMapEnabled){
		foveationCreateInfo.flags =
			XR_SWAPCHAIN_CREATE_FOVEATION_FRAGMENT_DENSITY_MAP_BIT_FB;
		info.next = &foveationCreateInfo;
	}
	info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
	                  XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
	if(g.attachmentFormat != g.swapchainFormat)
		info.usageFlags |= XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT;
	info.format = g.swapchainFormat;
	info.sampleCount = 1;
	info.faceCount = 1;
	info.arraySize = 2;
	info.mipCount = 1;

	// Keep the two axes on one common scale. Independently clamping width and
	// height can distort the projection whenever only one runtime maximum is
	// reached. If the runtime cannot allocate the requested swapchain, retain
	// the persisted request and retry the nearest lower menu presets for this
	// launch only.
	int scaleCandidates[presetCount];
	int scaleCandidateCount = 0;
	scaleCandidates[scaleCandidateCount++] = renderScalePercent;
	for(int i = presetCount-1; i >= 0; i--){
		const int preset = kRenderScalePresets[i];
		if(preset < renderScalePercent)
			scaleCandidates[scaleCandidateCount++] = preset;
	}

	uint32_t previousWidth = 0;
	uint32_t previousHeight = 0;
	int selectedScalePercent = 0;
	double selectedEffectiveScalePercent = 0.0;
	for(int candidateIndex = 0;
	    candidateIndex < scaleCandidateCount;
	    candidateIndex++){
		const int candidateScalePercent = scaleCandidates[candidateIndex];
		double uniformScale = (double)candidateScalePercent/100.0;
		const double maxWidthScale = (double)maxWidth/recommendedWidth;
		const double maxHeightScale = (double)maxHeight/recommendedHeight;
		if(uniformScale > maxWidthScale)
			uniformScale = maxWidthScale;
		if(uniformScale > maxHeightScale)
			uniformScale = maxHeightScale;

		uint32_t candidateWidth =
			(uint32_t)(recommendedWidth*uniformScale+0.5);
		uint32_t candidateHeight =
			(uint32_t)(recommendedHeight*uniformScale+0.5);
		if(MatchedProfile::active){
			candidateWidth=uint32_t(MatchedProfile::requested.at("width"));
			candidateHeight=uint32_t(MatchedProfile::requested.at("height"));
			if(candidateWidth>maxWidth || candidateHeight>maxHeight){ LOGE("Quest profile exceeds runtime image limits"); return false; }
		}
		// Rounding should already respect the common maximum scale. Keep the
		// final values defensive without deriving a second per-axis scale.
		if(candidateWidth > maxWidth)
			candidateWidth = maxWidth;
		if(candidateHeight > maxHeight)
			candidateHeight = maxHeight;
		const double widthScale =
			(double)candidateWidth/recommendedWidth;
		const double heightScale =
			(double)candidateHeight/recommendedHeight;
		const double candidateEffectiveScalePercent =
			(widthScale < heightScale ? widthScale : heightScale)*100.0;

		if(candidateWidth == previousWidth &&
		   candidateHeight == previousHeight)
			continue;
		previousWidth = candidateWidth;
		previousHeight = candidateHeight;

		info.width = candidateWidth;
		info.height = candidateHeight;
		XrSwapchain candidateSwapchain = XR_NULL_HANDLE;
		XrResult createResult =
			xrCreateSwapchain(g.session, &info, &candidateSwapchain);
		if(XR_FAILED(createResult) && g.isPicoRuntime &&
		   g.attachmentFormat != g.swapchainFormat && !MatchedProfile::active){
			int64_t unormFallback = 0;
			const int64_t fallbackOrder[] = {
				VK_FORMAT_R8G8B8A8_UNORM,
				VK_FORMAT_B8G8R8A8_UNORM,
			};
			for(int64_t want : fallbackOrder){
				for(int64_t have : formats){
					if(have == want){
						unormFallback = want;
						break;
					}
				}
				if(unormFallback != 0)
					break;
			}
			if(unormFallback != 0){
				LOGW("xrCreateSwapchain mutable SRGB format %lld failed (%d); "
				     "retrying UNORM fallback %lld",
				     (long long)g.swapchainFormat, (int)createResult,
				     (long long)unormFallback);
				info.format = unormFallback;
				info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
				                  XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
				createResult = xrCreateSwapchain(g.session, &info, &candidateSwapchain);
				if(XR_SUCCEEDED(createResult)){
					g.swapchainFormat = unormFallback;
					g.attachmentFormat = (VkFormat)unormFallback;
				}else{
					info.format = g.swapchainFormat;
					info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
					                  XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
					                  XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT;
				}
			}
		}
		if(XR_SUCCEEDED(createResult)){
			g.swapchain = candidateSwapchain;
			g.renderWidth = candidateWidth;
			g.renderHeight = candidateHeight;
			selectedScalePercent = candidateScalePercent;
			selectedEffectiveScalePercent =
				MatchedProfile::active ? MatchedProfile::requested.at("scale") : candidateEffectiveScalePercent;
			break;
		}
		LOGW("xrCreateSwapchain %ux%u (request %d%%, candidate %d%%, "
		     "effective %.2f%%) failed: %d; trying a lower preset",
			candidateWidth, candidateHeight, renderScalePercent,
			candidateScalePercent, candidateEffectiveScalePercent,
			(int)createResult);
		if(MatchedProfile::active) return false; // Exact profile extents never silently fall back.
	}
	if(g.swapchain == XR_NULL_HANDLE){
		LOGE("xrCreateSwapchain failed for requested %d%% and all lower presets",
		     renderScalePercent);
		return false;
	}
	g.renderScaleSelectedPresetPercent = selectedScalePercent;
	g.renderScaleEffectivePercent = (float)selectedEffectiveScalePercent;
	if(MatchedProfile::active) g.renderScaleEffectivePercent=float(MatchedProfile::requested.at("scale"));
	if(selectedScalePercent < renderScalePercent)
		g.renderScaleFallbackReason =
			RENDER_SCALE_FALLBACK_SWAPCHAIN_ALLOCATION;
	else if(selectedEffectiveScalePercent+0.5 <
	        (double)renderScalePercent)
		g.renderScaleFallbackReason =
			RENDER_SCALE_FALLBACK_RUNTIME_LIMIT;
	const bool renderScaleFallback =
		g.renderScaleFallbackReason != RENDER_SCALE_FALLBACK_NONE;
	// Keep the user's request intact. The menu exposes REQUEST and ACTIVE
	// separately and highlights this fallback in red. Retrying this OpenXR
	// allocation next launch is safe because it already recovered in-process.
	// Only a later librw allocation failure writes emergency 100% for recovery.
	if(g.renderScaleFallbackReason ==
	   RENDER_SCALE_FALLBACK_SWAPCHAIN_ALLOCATION){
		char requestText[16], actualText[16], reasonText[16];
		snprintf(requestText, sizeof(requestText), "%d", renderScalePercent);
		snprintf(actualText, sizeof(actualText), "%d", selectedScalePercent);
		snprintf(reasonText, sizeof(reasonText), "%d",
			g.renderScaleFallbackReason);
		const bool saved =
			WritePrivateProfileStringA("VR", "RenderScaleLastFallbackRequest",
				requestText, settingsPath) &&
			WritePrivateProfileStringA("VR", "RenderScaleLastFallbackPercent",
				actualText, settingsPath) &&
			WritePrivateProfileStringA("VR", "RenderScaleLastFallbackReason",
				reasonText, settingsPath);
		g.previousRenderScaleFallbackRequestedPercent = renderScalePercent;
		g.previousRenderScaleFallbackPercent = selectedScalePercent;
		g.previousRenderScaleFallbackReason = g.renderScaleFallbackReason;
		if(!saved)
			LOGE("could not persist render-scale fallback status %d%% -> %d%%",
			     renderScalePercent, selectedScalePercent);
		else
			LOGW("render-scale fallback recorded without changing request: %d%% -> %d%%",
			     renderScalePercent, selectedScalePercent);
	}
	LOGI("per-eye render target: %ux%u (requested %d%%, selected %d%%, "
	     "effective %.2f%%, fallback %s)",
		g.renderWidth, g.renderHeight, renderScalePercent,
		selectedScalePercent, selectedEffectiveScalePercent,
		getRenderScaleFallbackReasonName(g.renderScaleFallbackReason));
	if(renderScaleFallback)
		LOGW("render scale fallback active: request=%d%% actual=%.2f%% "
		     "reason=%s",
			renderScalePercent, selectedEffectiveScalePercent,
			getRenderScaleFallbackReasonName(g.renderScaleFallbackReason));

	uint32_t imageCount = 0;
	xrEnumerateSwapchainImages(g.swapchain, 0, &imageCount, nullptr);
	std::vector<XrSwapchainImageVulkan2KHR> xrImages(
		imageCount, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
	std::vector<XrSwapchainImageFoveationVulkanFB> xrFoveation(
		imageCount, { XR_TYPE_SWAPCHAIN_IMAGE_FOVEATION_VULKAN_FB });
	if(g.hasFoveationExt && g.fragmentDensityMapEnabled){
		for(uint32_t i = 0; i < imageCount; i++)
			xrImages[i].next = &xrFoveation[i];
	}
	XR_CHECK(xrEnumerateSwapchainImages(
	             g.swapchain, imageCount, &imageCount,
	             (XrSwapchainImageBaseHeader *)xrImages.data()),
	         "xrEnumerateSwapchainImages");

	g.images.resize(imageCount);
	g.foveationSwapchainReady = g.hasFoveationExt && g.fragmentDensityMapEnabled && imageCount > 0;
	for(uint32_t i = 0; i < imageCount; i++){
		g.images[i].image = xrImages[i].image;
		g.images[i].foveationImage = VK_NULL_HANDLE;
		g.images[i].foveationView = VK_NULL_HANDLE;
		if(g.foveationSwapchainReady){
			if(xrFoveation[i].image == VK_NULL_HANDLE){
				g.foveationSwapchainReady = false;
			}else{
				g.images[i].foveationImage = xrFoveation[i].image;
				VkImageViewCreateInfo fdmViewInfo = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
				fdmViewInfo.image = xrFoveation[i].image;
				fdmViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
				fdmViewInfo.format = VK_FORMAT_R8G8_UNORM;
				fdmViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				fdmViewInfo.subresourceRange.baseMipLevel = 0;
				fdmViewInfo.subresourceRange.levelCount = 1;
				fdmViewInfo.subresourceRange.baseArrayLayer = 0;
				fdmViewInfo.subresourceRange.layerCount = 2;
				if(vkCreateImageView(g.device, &fdmViewInfo, nullptr, &g.images[i].foveationView) != VK_SUCCESS){
					LOGW("vkCreateImageView for foveation image %u failed; disabling FDM", i);
					g.foveationSwapchainReady = false;
				}
			}
		}
	}
	if(!g.foveationSwapchainReady){
		for(SwapchainImage &img : g.images){
			if(img.foveationView){
				vkDestroyImageView(g.device, img.foveationView, nullptr);
				img.foveationView = VK_NULL_HANDLE;
			}
			img.foveationImage = VK_NULL_HANDLE;
		}
		if(g.fragmentShadingRateEnabled){
			const int savedFov = GetPrivateProfileIntA("VR", "FoveationLevel",
				g.requestedFoveationLevel, settingsPath);
			xrvk::setFoveationLevel(savedFov);
		}
	}else{
		LOGI("foveation FDM swapchain ready: %u images (%ux%u density map)",
		     imageCount, xrFoveation[0].width, xrFoveation[0].height);
		g.eyeTrackedFoveationEnabled = GetPrivateProfileIntA(
			"VR", "EyeTrackedFoveation", 1, settingsPath) != 0;
		const int savedFov = GetPrivateProfileIntA("VR", "FoveationLevel",
			g.requestedFoveationLevel, settingsPath);
		xrvk::setFoveationLevel(savedFov);
	}
	g.compositorSharpeningMode = GetPrivateProfileIntA(
		"VR", "CompositorSharpening", COMPOSITOR_SHARPENING_NORMAL, settingsPath);
	if(g.compositorSharpeningMode < COMPOSITOR_SHARPENING_OFF)
		g.compositorSharpeningMode = COMPOSITOR_SHARPENING_OFF;
	if(g.compositorSharpeningMode >= COMPOSITOR_SHARPENING_COUNT)
		g.compositorSharpeningMode = COMPOSITOR_SHARPENING_COUNT - 1;
	g.curvedTheaterEnabled = GetPrivateProfileIntA(
		"VR", "CurvedTheater", 1, settingsPath) != 0;
	g.visibilityMaskEnabled = GetPrivateProfileIntA(
		"VR", "VisibilityMask", 1, settingsPath) != 0;
	g.depthLayerEnabled = GetPrivateProfileIntA(
		"VR", "DepthLayerSubmit", 0, settingsPath) != 0;
	LOGI("swapchain: %u images, format %lld", imageCount, (long long)g.swapchainFormat);
	LOGI("colour output: swapchain format %lld, attachment format %d",
	     (long long)g.swapchainFormat, (int)g.attachmentFormat);

	if(g.hasSpaceWarpExt && g.spaceWarpWidth > 0 && g.spaceWarpHeight > 0){
		auto hasSwapFormat = [&](int64_t want){
			for(int64_t have : formats)
				if(have == want) return true;
			return false;
		};
		const VkFormat swDepthCandidates[] = {
			VK_FORMAT_D32_SFLOAT,
			VK_FORMAT_D24_UNORM_S8_UINT,
			VK_FORMAT_D32_SFLOAT_S8_UINT,
			VK_FORMAT_D16_UNORM,
		};
		VkFormat swDepthFormat = VK_FORMAT_UNDEFINED;
		for(VkFormat cand : swDepthCandidates){
			if(hasSwapFormat((int64_t)cand)){
				swDepthFormat = cand;
				break;
			}
		}
		if(hasSwapFormat((int64_t)VK_FORMAT_R16G16B16A16_SFLOAT) &&
		   swDepthFormat != VK_FORMAT_UNDEFINED){
			XrSwapchainCreateInfo mvInfo = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
			mvInfo.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
			                    XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
			mvInfo.format = (int64_t)VK_FORMAT_R16G16B16A16_SFLOAT;
			mvInfo.sampleCount = 1;
			mvInfo.width = g.spaceWarpWidth;
			mvInfo.height = g.spaceWarpHeight;
			mvInfo.faceCount = 1;
			mvInfo.arraySize = 2;
			mvInfo.mipCount = 1;

			XrSwapchainCreateInfo dpInfo = mvInfo;
			dpInfo.usageFlags = XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
			                    XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
			dpInfo.format = (int64_t)swDepthFormat;

			bool swDepthTransferDst = true;
			bool swOk = XR_SUCCEEDED(xrCreateSwapchain(g.session, &mvInfo, &g.spaceWarpMotionSwapchain));
			if(swOk){
				if(XR_FAILED(xrCreateSwapchain(g.session, &dpInfo, &g.spaceWarpDepthSwapchain))){
					swDepthTransferDst = false;
					dpInfo.usageFlags = XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
					swOk = XR_SUCCEEDED(xrCreateSwapchain(g.session, &dpInfo, &g.spaceWarpDepthSwapchain));
				}
			}
			if(swOk){
				uint32_t mvCount = 0, dpCount = 0;
				xrEnumerateSwapchainImages(g.spaceWarpMotionSwapchain, 0, &mvCount, nullptr);
				xrEnumerateSwapchainImages(g.spaceWarpDepthSwapchain, 0, &dpCount, nullptr);
				std::vector<XrSwapchainImageVulkan2KHR> mvImgs(
					mvCount, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
				std::vector<XrSwapchainImageVulkan2KHR> dpImgs(
					dpCount, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
				swOk = mvCount > 0 && dpCount > 0 &&
					XR_SUCCEEDED(xrEnumerateSwapchainImages(
						g.spaceWarpMotionSwapchain, mvCount, &mvCount,
						(XrSwapchainImageBaseHeader *)mvImgs.data())) &&
					XR_SUCCEEDED(xrEnumerateSwapchainImages(
						g.spaceWarpDepthSwapchain, dpCount, &dpCount,
						(XrSwapchainImageBaseHeader *)dpImgs.data()));
				if(swOk){
					g.spaceWarpMotionViews.resize(mvCount, VK_NULL_HANDLE);
					for(uint32_t i = 0; i < mvCount && swOk; i++){
						VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
						vi.image = mvImgs[i].image;
						vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
						vi.format = VK_FORMAT_R16G16B16A16_SFLOAT;
						vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
						vi.subresourceRange.levelCount = 1;
						vi.subresourceRange.layerCount = 2;
						if(vkCreateImageView(g.device, &vi, nullptr, &g.spaceWarpMotionViews[i]) != VK_SUCCESS)
							swOk = false;
					}
					const VkImageAspectFlags swDepthAspect =
						(swDepthFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
						 swDepthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT) ?
						(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) :
						VK_IMAGE_ASPECT_DEPTH_BIT;
					g.spaceWarpDepthImages.resize(dpCount, VK_NULL_HANDLE);
					g.spaceWarpDepthViews.resize(dpCount, VK_NULL_HANDLE);
					for(uint32_t i = 0; i < dpCount && swOk; i++){
						g.spaceWarpDepthImages[i] = dpImgs[i].image;
						VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
						vi.image = dpImgs[i].image;
						vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
						vi.format = swDepthFormat;
						vi.subresourceRange.aspectMask = swDepthAspect;
						vi.subresourceRange.levelCount = 1;
						vi.subresourceRange.layerCount = 2;
						if(vkCreateImageView(g.device, &vi, nullptr, &g.spaceWarpDepthViews[i]) != VK_SUCCESS)
							swOk = false;
					}
				}
			}
			if(swOk){
				g.spaceWarpDepthFormat = swDepthFormat;
				g.spaceWarpDepthSupportsTransferDst = swDepthTransferDst;
				g.spaceWarpReady = true;
				g.spaceWarpEnabled = GetPrivateProfileIntA("VR", "SpaceWarp", 0, settingsPath) != 0;
				LOGI("XR_FB_space_warp ready: %ux%u motion=%u depth=%u format=%d enabled=%d",
				     g.spaceWarpWidth, g.spaceWarpHeight,
				     (unsigned)g.spaceWarpMotionViews.size(),
				     (unsigned)g.spaceWarpDepthViews.size(),
				     (int)swDepthFormat, g.spaceWarpEnabled ? 1 : 0);
			}else{
				for(VkImageView v : g.spaceWarpMotionViews)
					if(v) vkDestroyImageView(g.device, v, nullptr);
				for(VkImageView v : g.spaceWarpDepthViews)
					if(v) vkDestroyImageView(g.device, v, nullptr);
				g.spaceWarpMotionViews.clear();
				g.spaceWarpDepthImages.clear();
				g.spaceWarpDepthViews.clear();
				g.spaceWarpDepthSupportsTransferDst = false;
				if(g.spaceWarpMotionSwapchain){
					xrDestroySwapchain(g.spaceWarpMotionSwapchain);
					g.spaceWarpMotionSwapchain = XR_NULL_HANDLE;
				}
				if(g.spaceWarpDepthSwapchain){
					xrDestroySwapchain(g.spaceWarpDepthSwapchain);
					g.spaceWarpDepthSwapchain = XR_NULL_HANDLE;
				}
				LOGW("XR_FB_space_warp swapchain setup failed; disabled");
			}
		}
	}

	// Optional XR_KHR_composition_layer_depth swapchain for positional timewarp
	// when AppSW is unavailable or disabled. If SpaceWarp already created a
	// stereo depth swapchain, reuse it instead of allocating a second one.
	if(g.hasDepthLayerExt){
		if(g.spaceWarpReady){
			g.depthLayerReady = true;
			g.depthLayerWidth = g.spaceWarpWidth;
			g.depthLayerHeight = g.spaceWarpHeight;
			g.depthLayerFormat = g.spaceWarpDepthFormat;
			LOGI("XR_KHR_composition_layer_depth sharing SpaceWarp depth swapchain (%ux%u)",
			     g.depthLayerWidth, g.depthLayerHeight);
		}else if(g.depthLayerEnabled){
			auto hasSwapFormat = [&](int64_t want){
				for(int64_t have : formats)
					if(have == want) return true;
				return false;
			};
			const VkFormat depthCandidates[] = {
				VK_FORMAT_D32_SFLOAT,
				VK_FORMAT_D16_UNORM,
				VK_FORMAT_D24_UNORM_S8_UINT,
				VK_FORMAT_D32_SFLOAT_S8_UINT,
			};
			VkFormat dlFormat = VK_FORMAT_UNDEFINED;
			for(VkFormat cand : depthCandidates){
				if(!hasSwapFormat((int64_t)cand))
					continue;
				VkFormatProperties fp = {};
				vkGetPhysicalDeviceFormatProperties(g.physicalDevice, cand, &fp);
				if((fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0){
					dlFormat = cand;
					break;
				}
			}
			if(dlFormat != VK_FORMAT_UNDEFINED){
				const uint32_t dlW = g.renderWidth > 1 ? g.renderWidth / 2 : 1;
				const uint32_t dlH = g.renderHeight > 1 ? g.renderHeight / 2 : 1;
				XrSwapchainCreateInfo dlInfo = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
				// Request TRANSFER_DST alongside DEPTH_STENCIL_ATTACHMENT so desktop
				// drivers can populate the depth layer via vkCmdBlitImage / compute+copy
				// (avoiding AMD amdvlk64.dll crashes on depth-only multiview vkCmdDraw).
				// Never request SAMPLED_BIT (avoids VUID-VkImageViewCreateInfo-usage-02275).
				dlInfo.usageFlags = XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
				                    XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
				dlInfo.format = (int64_t)dlFormat;
				dlInfo.sampleCount = 1;
				dlInfo.width = dlW;
				dlInfo.height = dlH;
				dlInfo.faceCount = 1;
				dlInfo.arraySize = 2;
				dlInfo.mipCount = 1;
				bool dlTransferDst = true;
				XrResult dlCreateRes = xrCreateSwapchain(g.session, &dlInfo, &g.depthLayerSwapchain);
				if(XR_FAILED(dlCreateRes)){
					dlTransferDst = false;
					dlInfo.usageFlags = XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
					dlCreateRes = xrCreateSwapchain(g.session, &dlInfo, &g.depthLayerSwapchain);
				}
				if(XR_SUCCEEDED(dlCreateRes)){
					uint32_t dlCount = 0;
					xrEnumerateSwapchainImages(g.depthLayerSwapchain, 0, &dlCount, nullptr);
					std::vector<XrSwapchainImageVulkan2KHR> dlImgs(
						dlCount, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
					bool dlOk = dlCount > 0 && XR_SUCCEEDED(xrEnumerateSwapchainImages(
						g.depthLayerSwapchain, dlCount, &dlCount,
						(XrSwapchainImageBaseHeader *)dlImgs.data()));
					if(dlOk){
						const VkImageAspectFlags dlAspect =
							(dlFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
							 dlFormat == VK_FORMAT_D32_SFLOAT_S8_UINT) ?
							(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) :
							VK_IMAGE_ASPECT_DEPTH_BIT;
						g.depthLayerImages.resize(dlCount, VK_NULL_HANDLE);
						g.depthLayerViews.resize(dlCount, VK_NULL_HANDLE);
						for(uint32_t i = 0; i < dlCount && dlOk; i++){
							if(dlImgs[i].image == VK_NULL_HANDLE){
								dlOk = false;
								break;
							}
							g.depthLayerImages[i] = dlImgs[i].image;
							VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
							vi.image = dlImgs[i].image;
							vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
							vi.format = dlFormat;
							vi.subresourceRange.aspectMask = dlAspect;
							vi.subresourceRange.levelCount = 1;
							vi.subresourceRange.layerCount = 2;
							if(vkCreateImageView(g.device, &vi, nullptr, &g.depthLayerViews[i]) != VK_SUCCESS)
								dlOk = false;
						}
					}
					if(dlOk){
						g.depthLayerWidth = dlW;
						g.depthLayerHeight = dlH;
						g.depthLayerFormat = dlFormat;
						g.depthLayerSupportsTransferDst = dlTransferDst;
						g.depthLayerReady = true;
						LOGI("XR_KHR_composition_layer_depth ready: %ux%u format=%d transferDst=%d (%u images)",
						     dlW, dlH, (int)dlFormat, dlTransferDst ? 1 : 0, dlCount);
					}else{
						for(VkImageView v : g.depthLayerViews)
							if(v) vkDestroyImageView(g.device, v, nullptr);
						g.depthLayerImages.clear();
						g.depthLayerViews.clear();
						g.depthLayerSupportsTransferDst = false;
						xrDestroySwapchain(g.depthLayerSwapchain);
						g.depthLayerSwapchain = XR_NULL_HANDLE;
					}
				}
			}
		}
	}

	// UI overlay swapchain. It accommodates both the compact 512x128 debug
	// strip and the desktop-sized 1024x768 menu without recreating an OpenXR
	// swapchain while the menu is being opened.
	{
		g.debugWidth = 1024;
		g.debugHeight = kDebugMenuHeight+kRecordingHudHeight;
		XrSwapchainCreateInfo dinfo = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
		dinfo.usageFlags = XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT |
		                   XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
		dinfo.format = g.swapchainFormat;
		dinfo.sampleCount = 1;
		dinfo.width = (uint32_t)g.debugWidth;
		dinfo.height = (uint32_t)g.debugHeight;
		dinfo.faceCount = 1;
		dinfo.arraySize = 1;
		dinfo.mipCount = 1;
		if(XR_SUCCEEDED(xrCreateSwapchain(g.session, &dinfo, &g.debugSwapchain))){
			uint32_t count = 0;
			xrEnumerateSwapchainImages(g.debugSwapchain, 0, &count, nullptr);
			std::vector<XrSwapchainImageVulkan2KHR> imgs(
				count, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
			if(XR_SUCCEEDED(xrEnumerateSwapchainImages(
			       g.debugSwapchain, count, &count,
			       (XrSwapchainImageBaseHeader *)imgs.data()))){
				g.debugImages.resize(count);
				for(uint32_t i = 0; i < count; i++)
					g.debugImages[i] = imgs[i].image;
			}
		}else{
			LOGE("debug overlay swapchain unavailable");
			g.debugSwapchain = XR_NULL_HANDLE;
		}
	}
	return true;
}

bool
createDepthBuffer(void)
{
	const VkFormat candidates[] = {
		VK_FORMAT_D24_UNORM_S8_UINT,
		VK_FORMAT_D32_SFLOAT_S8_UINT,
		VK_FORMAT_D32_SFLOAT,
		VK_FORMAT_D16_UNORM,
	};
	bool chosen = false;
	for(VkFormat format : candidates){
		VkFormatProperties properties;
		vkGetPhysicalDeviceFormatProperties(g.physicalDevice, format, &properties);
		if(properties.optimalTilingFeatures &
		   VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT){
			g.depthFormat = format;
			chosen = true;
			break;
		}
	}
	if(!chosen){
		LOGE("no usable depth format");
		return false;
	}

	VkImageCreateInfo imageInfo = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = g.depthFormat;
	imageInfo.extent = { g.renderWidth, g.renderHeight, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 2;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	VK_CHECK(vkCreateImage(g.device, &imageInfo, nullptr, &g.depthImage), "vkCreateImage(depth)");

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(g.device, g.depthImage, &requirements);
	uint32_t typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return false;

	VkMemoryAllocateInfo allocInfo = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	VK_CHECK(vkAllocateMemory(g.device, &allocInfo, nullptr, &g.depthMemory),
	         "vkAllocateMemory(depth)");
	VK_CHECK(vkBindImageMemory(g.device, g.depthImage, g.depthMemory, 0),
	         "vkBindImageMemory(depth)");

	VkImageViewCreateInfo viewInfo = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
	viewInfo.image = g.depthImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = g.depthFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = 2;
	VK_CHECK(vkCreateImageView(g.device, &viewInfo, nullptr, &g.depthView),
	         "vkCreateImageView(depth)");
	return true;
}

bool
createRenderPass(void)
{
	VkAttachmentDescription attachments[2] = {};
	attachments[0].format = g.attachmentFormat;
	attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	attachments[1].format = g.depthFormat;
	attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	// Depth is never read after the pass, and discarding it saves the tiler a
	// full writeback of a two-layer depth surface every frame.
	attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VkAttachmentReference colourRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
	VkAttachmentReference depthRef = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };

	VkSubpassDescription subpass = {};
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colourRef;
	subpass.pDepthStencilAttachment = &depthRef;

	VkSubpassDependency dependency = {};
	dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
	dependency.dstSubpass = 0;
	dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                          VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
	dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                          VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
	dependency.srcAccessMask = 0;
	dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
	                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

	// Both views in one subpass. The correlation mask tells the driver the two
	// views are spatially coherent, which is what lets the tiler share work.
	const uint32_t viewMask = 0x3;
	const uint32_t correlationMask = 0x3;
	VkRenderPassMultiviewCreateInfo multiview = {
		VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO };
	multiview.subpassCount = 1;
	multiview.pViewMasks = &viewMask;
	multiview.correlationMaskCount = 1;
	multiview.pCorrelationMasks = &correlationMask;

	VkRenderPassCreateInfo info = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
	info.pNext = &multiview;
	info.attachmentCount = 2;
	info.pAttachments = attachments;
	info.subpassCount = 1;
	info.pSubpasses = &subpass;
	info.dependencyCount = 1;
	info.pDependencies = &dependency;
	VK_CHECK(vkCreateRenderPass(g.device, &info, nullptr, &g.renderPass), "vkCreateRenderPass");
	return true;
}

bool
createPipeline(void)
{
	VkDescriptorSetLayoutBinding uboBinding = {};
	uboBinding.binding = 0;
	uboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	uboBinding.descriptorCount = 1;
	uboBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

	VkDescriptorSetLayoutCreateInfo layoutInfo = {
		VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	layoutInfo.bindingCount = 1;
	layoutInfo.pBindings = &uboBinding;
	VK_CHECK(vkCreateDescriptorSetLayout(g.device, &layoutInfo, nullptr,
	                                     &g.descriptorSetLayout),
	         "vkCreateDescriptorSetLayout");

	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(PushConstants);

	VkPipelineLayoutCreateInfo pipelineLayoutInfo = {
		VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	pipelineLayoutInfo.setLayoutCount = 1;
	pipelineLayoutInfo.pSetLayouts = &g.descriptorSetLayout;
	pipelineLayoutInfo.pushConstantRangeCount = 1;
	pipelineLayoutInfo.pPushConstantRanges = &pushRange;
	VK_CHECK(vkCreatePipelineLayout(g.device, &pipelineLayoutInfo, nullptr,
	                                &g.pipelineLayout),
	         "vkCreatePipelineLayout");

	VkShaderModule vertexModule = createShaderModule(kBringupVertSpv, sizeof(kBringupVertSpv));
	VkShaderModule fragmentModule = createShaderModule(kBringupFragSpv, sizeof(kBringupFragSpv));
	if(vertexModule == VK_NULL_HANDLE || fragmentModule == VK_NULL_HANDLE)
		return false;

	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vertexModule;
	stages[0].pName = "main";
	stages[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = fragmentModule;
	stages[1].pName = "main";

	VkVertexInputBindingDescription binding = { 0, sizeof(Vertex),
	                                            VK_VERTEX_INPUT_RATE_VERTEX };
	VkVertexInputAttributeDescription attributes[2] = {
		{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32_t)offsetof(Vertex, position) },
		{ 1, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32_t)offsetof(Vertex, normal) },
	};

	VkPipelineVertexInputStateCreateInfo vertexInput = {
		VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	vertexInput.vertexBindingDescriptionCount = 1;
	vertexInput.pVertexBindingDescriptions = &binding;
	vertexInput.vertexAttributeDescriptionCount = 2;
	vertexInput.pVertexAttributeDescriptions = attributes;

	VkPipelineInputAssemblyStateCreateInfo inputAssembly = {
		VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
	inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

	VkPipelineViewportStateCreateInfo viewportState = {
		VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rasteriser = {
		VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
	rasteriser.polygonMode = VK_POLYGON_MODE_FILL;
	rasteriser.cullMode = VK_CULL_MODE_BACK_BIT;
	// Vulkan's flipped Y makes the winding of the source geometry come out
	// clockwise on screen.
	rasteriser.frontFace = VK_FRONT_FACE_CLOCKWISE;
	rasteriser.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo multisample = {
		VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
	multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineDepthStencilStateCreateInfo depthStencil = {
		VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
	depthStencil.depthTestEnable = VK_TRUE;
	depthStencil.depthWriteEnable = VK_TRUE;
	depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

	VkPipelineColorBlendAttachmentState blendAttachment = {};
	blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

	VkPipelineColorBlendStateCreateInfo colourBlend = {
		VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
	colourBlend.attachmentCount = 1;
	colourBlend.pAttachments = &blendAttachment;

	const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT,
	                                         VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dynamicState = {
		VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
	dynamicState.dynamicStateCount = 2;
	dynamicState.pDynamicStates = dynamicStates;

	VkGraphicsPipelineCreateInfo info = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
	info.stageCount = 2;
	info.pStages = stages;
	info.pVertexInputState = &vertexInput;
	info.pInputAssemblyState = &inputAssembly;
	info.pViewportState = &viewportState;
	info.pRasterizationState = &rasteriser;
	info.pMultisampleState = &multisample;
	info.pDepthStencilState = &depthStencil;
	info.pColorBlendState = &colourBlend;
	info.pDynamicState = &dynamicState;
	info.layout = g.pipelineLayout;
	info.renderPass = g.renderPass;
	info.subpass = 0;

	VkResult result = vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &info,
	                                            nullptr, &g.pipeline);
	vkDestroyShaderModule(g.device, vertexModule, nullptr);
	vkDestroyShaderModule(g.device, fragmentModule, nullptr);
	VK_CHECK(result, "vkCreateGraphicsPipelines");
	return true;
}

bool
createSwapchainImageViews(void)
{
	VkCommandPoolCreateInfo poolInfo = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
	poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	poolInfo.queueFamilyIndex = g.queueFamily;
	VK_CHECK(vkCreateCommandPool(g.device, &poolInfo, nullptr, &g.commandPool),
	         "vkCreateCommandPool");

	for(SwapchainImage &image : g.images){
		VkImageViewCreateInfo viewInfo = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		viewInfo.image = image.image;
		viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
		viewInfo.format = g.attachmentFormat;
		viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		viewInfo.subresourceRange.levelCount = 1;
		viewInfo.subresourceRange.layerCount = 2;
		VK_CHECK(vkCreateImageView(g.device, &viewInfo, nullptr, &image.view),
		         "vkCreateImageView(colour)");
	}
	return true;
}

bool
createPerImageBringupResources(void)
{
	const uint32_t imageCount = (uint32_t)g.images.size();

	VkDescriptorPoolSize poolSize = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, imageCount };
	VkDescriptorPoolCreateInfo descriptorPoolInfo = {
		VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
	descriptorPoolInfo.maxSets = imageCount;
	descriptorPoolInfo.poolSizeCount = 1;
	descriptorPoolInfo.pPoolSizes = &poolSize;
	VK_CHECK(vkCreateDescriptorPool(g.device, &descriptorPoolInfo, nullptr,
	                                &g.descriptorPool),
	         "vkCreateDescriptorPool");

	for(uint32_t i = 0; i < imageCount; i++){
		SwapchainImage &image = g.images[i];

		const VkImageView attachments[2] = { image.view, g.depthView };
		VkFramebufferCreateInfo framebufferInfo = {
			VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
		framebufferInfo.renderPass = g.renderPass;
		framebufferInfo.attachmentCount = 2;
		framebufferInfo.pAttachments = attachments;
		framebufferInfo.width = g.renderWidth;
		framebufferInfo.height = g.renderHeight;
		// Multiview drives the layer count through the view mask, so the
		// framebuffer itself is declared single-layer.
		framebufferInfo.layers = 1;
		VK_CHECK(vkCreateFramebuffer(g.device, &framebufferInfo, nullptr,
		                             &image.framebuffer),
		         "vkCreateFramebuffer");

		VkCommandBufferAllocateInfo commandInfo = {
			VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
		commandInfo.commandPool = g.commandPool;
		commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		commandInfo.commandBufferCount = 1;
		VK_CHECK(vkAllocateCommandBuffers(g.device, &commandInfo, &image.commandBuffer),
		         "vkAllocateCommandBuffers");

		VkFenceCreateInfo fenceInfo = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
		fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
		VK_CHECK(vkCreateFence(g.device, &fenceInfo, nullptr, &image.fence),
		         "vkCreateFence");

		if(!createBuffer(sizeof(Mat4) * 2, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &image.uniformBuffer, &image.uniformMemory))
			return false;
		VK_CHECK(vkMapMemory(g.device, image.uniformMemory, 0, sizeof(Mat4) * 2, 0,
		                     &image.uniformMapped),
		         "vkMapMemory(uniform)");

		VkDescriptorSetAllocateInfo setInfo = {
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
		setInfo.descriptorPool = g.descriptorPool;
		setInfo.descriptorSetCount = 1;
		setInfo.pSetLayouts = &g.descriptorSetLayout;
		VK_CHECK(vkAllocateDescriptorSets(g.device, &setInfo, &image.descriptorSet),
		         "vkAllocateDescriptorSets");

		VkDescriptorBufferInfo bufferInfo = { image.uniformBuffer, 0, sizeof(Mat4) * 2 };
		VkWriteDescriptorSet write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
		write.dstSet = image.descriptorSet;
		write.dstBinding = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		write.pBufferInfo = &bufferInfo;
		vkUpdateDescriptorSets(g.device, 1, &write, 0, nullptr);
	}
	return true;
}

} // namespace detail
} // namespace xrvk
