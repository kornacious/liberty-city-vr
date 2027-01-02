#include "xr_session_internal.h"
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
#include "DesktopMirror.h"
#endif
// For the game camera's view window, which the Im2D plane must match.
#include "android.h"

#include "minimal_profiler_layout.h"
#include "replay_benchmark_view.h"
#ifndef MIAMIVR_BRINGUP
#include "SimulationReplay.h"
#include "QuestAudio.h"
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <sys/syscall.h>
#endif
#include <time.h>
#include <unistd.h>

#include <vector>

#ifdef LIBERTYVR_DESKTOP
namespace RenderDebug {
xrvk::GraphicsContext sessionGraphics{};
long long sessionTime = 0;
bool sessionActive = false;
}
#endif

namespace xrvk {
namespace detail {

State g;

} // namespace detail

using namespace detail;

namespace {
// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void
drawScene(VkCommandBuffer commandBuffer)
{
	struct Instance { float x, y, z, sx, sy, sz, r, gr, b; };
	// A floor slab, a marker directly ahead, and a ring the head can be turned
	// through. Enough to read tracking, stereo separation and depth by eye.
	static const Instance instances[] = {
		{  0.0f, -0.05f,  0.0f, 8.0f, 0.1f, 8.0f, 0.16f, 0.17f, 0.22f },
		{  0.0f,  1.2f,  -2.0f, 0.3f, 0.3f, 0.3f, 0.95f, 0.35f, 0.55f },
		{  2.0f,  0.5f,   0.0f, 0.4f, 1.0f, 0.4f, 0.25f, 0.70f, 0.95f },
		{ -2.0f,  0.5f,   0.0f, 0.4f, 1.0f, 0.4f, 0.25f, 0.70f, 0.95f },
		{  0.0f,  0.5f,   2.0f, 0.4f, 1.0f, 0.4f, 0.95f, 0.75f, 0.25f },
		{  1.4f,  0.5f,  -1.4f, 0.4f, 1.0f, 0.4f, 0.40f, 0.90f, 0.45f },
		{ -1.4f,  0.5f,  -1.4f, 0.4f, 1.0f, 0.4f, 0.40f, 0.90f, 0.45f },
		{  1.4f,  0.5f,   1.4f, 0.4f, 1.0f, 0.4f, 0.85f, 0.85f, 0.35f },
		{ -1.4f,  0.5f,   1.4f, 0.4f, 1.0f, 0.4f, 0.85f, 0.85f, 0.35f },
	};

	for(const Instance &instance : instances){
		PushConstants push;
		push.model = translationScale(instance.x, instance.y, instance.z,
		                              instance.sx, instance.sy, instance.sz);
		push.tint[0] = instance.r;
		push.tint[1] = instance.gr;
		push.tint[2] = instance.b;
		push.tint[3] = 1.0f;
		vkCmdPushConstants(commandBuffer, g.pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT,
		                   0, sizeof(push), &push);
		vkCmdDrawIndexed(commandBuffer,
		                 (uint32_t)(sizeof(kCubeIndices)/sizeof(kCubeIndices[0])),
		                 1, 0, 0, 0);
	}
}

// Returns false when nothing was rendered. The caller must not submit a
// projection layer in that case: claiming a layer whose swapchain image was
// never acquired makes the compositor drop the frame, and Horizon OS replaces
// the app with its "still running" panel.
bool
renderLayer(const XrView trackedViews[2], XrSpace submitSpace)
{
	static ReplayBenchmark::ForwardView<XrView> snapshotView;
	XrView canonical[2]; const float origin[3]={0,0,0};
	if(snapshotView.Apply(trackedViews,canonical,1,origin,0)) MatchedProfile::StoreEyes(canonical);
	const XrView *views = trackedViews;
#ifndef MIAMIVR_BRINGUP
	static ReplayBenchmark::ForwardView<XrView> benchmarkView;
	XrView benchmarkViews[2];
	float neutral[3], neutralYaw = 0;
	const auto run = androidgame::SimulationReplayForwardViewRun();
	XrView workloadViews[2]={trackedViews[0],trackedViews[1]};
	if(run) MatchedProfile::ApplyEyes(workloadViews);
	g.replayForwardViewActive = !g.theaterMode && run &&
		androidgame::SimulationReplayForwardViewNeutralPose(neutral, &neutralYaw) &&
		benchmarkView.Apply(workloadViews, benchmarkViews, run, neutral, neutralYaw);
	if(g.replayForwardViewActive) views = benchmarkViews;
	else benchmarkView.Reset();
#endif
	// Everything below, including culling eye poses and the HUD, shares this
	// synthetic view. The caller submits its untouched runtime poses so the
	// compositor does not undo the deliberately head-independent camera.

	uint32_t imageIndex = 0;
	XrSwapchainImageAcquireInfo acquireInfo = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
	const XrResult acquired = xrAcquireSwapchainImage(g.swapchain, &acquireInfo,
	                                                  &imageIndex);
	if(XR_FAILED(acquired)){
		LOGE("xrAcquireSwapchainImage failed: %d", (int)acquired);
		return false;
	}

	XrSwapchainImageWaitInfo waitInfo = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
	waitInfo.timeout = XR_INFINITE_DURATION;
	if(XR_FAILED(xrWaitSwapchainImage(g.swapchain, &waitInfo))){
		XrSwapchainImageReleaseInfo releaseInfo = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
		xrReleaseSwapchainImage(g.swapchain, &releaseInfo);
		LOGE("xrWaitSwapchainImage failed");
		return false;
	}

	SwapchainImage &image = g.images[imageIndex];

	Mat4 viewProj[2];
	XrFovf renderFov[2] = { views[0].fov, views[1].fov };
	const float scopeZoom = androidgame::VrScopeZoomFactor();
	for(int eye = 0; eye < 2; eye++){
		if(scopeZoom > 1.0f){
			renderFov[eye].angleLeft =
				atanf(tanf(renderFov[eye].angleLeft)/scopeZoom);
			renderFov[eye].angleRight =
				atanf(tanf(renderFov[eye].angleRight)/scopeZoom);
			renderFov[eye].angleUp =
				atanf(tanf(renderFov[eye].angleUp)/scopeZoom);
			renderFov[eye].angleDown =
				atanf(tanf(renderFov[eye].angleDown)/scopeZoom);
		}
		g.currentEyeFovTanLrtb[eye][0] = tanf(renderFov[eye].angleLeft);
		g.currentEyeFovTanLrtb[eye][1] = tanf(renderFov[eye].angleRight);
		g.currentEyeFovTanLrtb[eye][2] = tanf(renderFov[eye].angleUp);
		g.currentEyeFovTanLrtb[eye][3] = tanf(renderFov[eye].angleDown);
		const Mat4 projection = projectionFromFov(
			renderFov[eye], XrMath::kProjectionNearZ, XrMath::kProjectionFarZ);
		const Mat4 viewMatrix = viewFromPose(views[eye].pose);
		viewProj[eye] = multiply(projection, viewMatrix);
	}

	// With a renderer installed the game owns the frame: it records and submits
	// through librw's Vulkan backend, so none of the bring-up scene's command
	// buffer, fence or descriptor state is touched.
	if(g.frameRenderer != nullptr){
		float matrices[2][16];
		memcpy(matrices[0], viewProj[0].m, sizeof(matrices[0]));
		memcpy(matrices[1], viewProj[1].m, sizeof(matrices[1]));

		// Head pose: the midpoint between the eyes, with the left eye's
		// orientation. Anchoring 2D content to one eye instead would make the
		// panel swing as the head rolls.
		XrPosef head = views[0].pose;
		head.position.x = (views[0].pose.position.x + views[1].pose.position.x) * 0.5f;
		head.position.y = (views[0].pose.position.y + views[1].pose.position.y) * 0.5f;
		head.position.z = (views[0].pose.position.z + views[1].pose.position.z) * 0.5f;

		// The plane has to subtend exactly what the game projected with, or a
		// screen coordinate maps to the wrong direction and world sprites
		// drift as the player moves. viewWindow holds the tangents of the
		// half angles, so the full width at distance d is 2*d*viewWindow.x.
		float viewWindowX = 0.6f, viewWindowY = 0.6f;
		androidgame::GetIm2DViewWindow(&viewWindowX, &viewWindowY);
		const float im2dDistance = 2.0f;
		const uint32_t frameW = (g.drsEnabled && !g.fragmentDensityMapEnabled && !g.theaterMode &&
		                         g.activeRenderWidth > 0 && g.activeRenderWidth <= g.renderWidth)
			? g.activeRenderWidth : g.renderWidth;
		const uint32_t frameH = (g.drsEnabled && !g.fragmentDensityMapEnabled && !g.theaterMode &&
		                         g.activeRenderHeight > 0 && g.activeRenderHeight <= g.renderHeight)
			? g.activeRenderHeight : g.renderHeight;
		const Mat4 im2dWorld = im2dPlane(head, (float)frameW,
		                                 (float)frameH, im2dDistance,
		                                 2.0f*im2dDistance*viewWindowX,
		                                 2.0f*im2dDistance*viewWindowY);
		g.frameSubmitSpace = submitSpace;
		g.frameInitialViews[0] = views[0];
		g.frameInitialViews[1] = views[1];
		g.frameLatchedViews[0] = views[0];
		g.frameLatchedViews[1] = views[1];
		g.framePoseLatched = false;
		g.frameIm2dDistance = im2dDistance;
		g.frameViewWindowX = viewWindowX;
		g.frameViewWindowY = viewWindowY;
		g.inImmersiveFrame = !g.theaterMode && !g.replayForwardViewActive && scopeZoom <= 1.0f;
		const float headPos[3] = {
			head.position.x, head.position.y, head.position.z
		};
		// Head yaw: where the head's forward (-Z rotated by the orientation)
		// lands in the horizontal plane. atan2(-fx, -fz) is 0 facing -Z and
		// grows turning left, matching a right-handed rotation about +Y.
		const XrQuaternionf &hq = head.orientation;
		const float fx = -(2.0f*(hq.x*hq.z + hq.y*hq.w));
		const float fz = -(1.0f - 2.0f*(hq.x*hq.x + hq.y*hq.y));
		const float headYaw = atan2f(-fx, -fz);
		const float headQuat[4] = { hq.x, hq.y, hq.z, hq.w };
		// The eye fov drives the game's sprite mathematics, mirroring the
		// desktop BeginEye handing the game an eye fov: coronas and other
		// screen-space effects size themselves from it.
		const float eyeFovDeg =
			(renderFov[0].angleRight-renderFov[0].angleLeft)*57.29578f;
		float eyePos[2][3];
		float eyeQuat[2][4];
		for(int eye = 0; eye < 2; eye++){
			eyePos[eye][0] = views[eye].pose.position.x;
			eyePos[eye][1] = views[eye].pose.position.y;
			eyePos[eye][2] = views[eye].pose.position.z;
			eyeQuat[eye][0] = views[eye].pose.orientation.x;
			eyeQuat[eye][1] = views[eye].pose.orientation.y;
			eyeQuat[eye][2] = views[eye].pose.orientation.z;
			eyeQuat[eye][3] = views[eye].pose.orientation.w;
		}
		g.currentFoveationView = g.foveationSwapchainReady ? image.foveationView : VK_NULL_HANDLE;
		g.currentSpaceWarpMotionView = VK_NULL_HANDLE;
		g.currentSpaceWarpDepthView = VK_NULL_HANDLE;
		g.spaceWarpFrameSubmitted = false;
		g.spaceWarpRecordedByRenderer = false;
		g.spaceWarpHistoryValidByRenderer = false;
		g.spaceWarpAppDeltaPose = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
		g.currentDepthLayerView = VK_NULL_HANDLE;
		g.currentDepthLayerImage = VK_NULL_HANDLE;
		g.currentDepthLayerTransferDst = false;
		g.depthLayerFrameSubmitted = false;
		g.depthLayerRecordedByRenderer = false;
		bool swMotionAcquired = false;
		bool swDepthAcquired = false;
		bool dlDepthAcquired = false;
		XrSwapchain activeDepthLayerSwapchain = XR_NULL_HANDLE;
		if(g.spaceWarpEnabled && g.spaceWarpReady && !g.theaterMode){
			uint32_t mvIndex = 0, dpIndex = 0;
			if(XR_SUCCEEDED(xrAcquireSwapchainImage(g.spaceWarpMotionSwapchain, &acquireInfo, &mvIndex))){
				swMotionAcquired = true;
				if(XR_SUCCEEDED(xrWaitSwapchainImage(g.spaceWarpMotionSwapchain, &waitInfo)) &&
				   XR_SUCCEEDED(xrAcquireSwapchainImage(g.spaceWarpDepthSwapchain, &acquireInfo, &dpIndex))){
					swDepthAcquired = true;
					if(XR_SUCCEEDED(xrWaitSwapchainImage(g.spaceWarpDepthSwapchain, &waitInfo)) &&
					   mvIndex < g.spaceWarpMotionViews.size() &&
					   dpIndex < g.spaceWarpDepthViews.size()){
						g.currentSpaceWarpMotionView = g.spaceWarpMotionViews[mvIndex];
						g.currentSpaceWarpDepthView = g.spaceWarpDepthViews[dpIndex];
					}
				}
			}
		}else if(g.depthLayerEnabled && g.depthLayerReady && !g.theaterMode){
			const bool useSharedSwDepth = (g.depthLayerSwapchain == XR_NULL_HANDLE && g.spaceWarpReady);
			activeDepthLayerSwapchain = useSharedSwDepth ? g.spaceWarpDepthSwapchain : g.depthLayerSwapchain;
			const std::vector<VkImageView> &viewsVec = useSharedSwDepth ? g.spaceWarpDepthViews : g.depthLayerViews;
			const std::vector<VkImage> &imgsVec = useSharedSwDepth ? g.spaceWarpDepthImages : g.depthLayerImages;
			const bool canTransferDst = useSharedSwDepth ? g.spaceWarpDepthSupportsTransferDst : g.depthLayerSupportsTransferDst;
			uint32_t dpIndex = 0;
			if(activeDepthLayerSwapchain != XR_NULL_HANDLE &&
			   XR_SUCCEEDED(xrAcquireSwapchainImage(activeDepthLayerSwapchain, &acquireInfo, &dpIndex))){
				dlDepthAcquired = true;
				if(XR_SUCCEEDED(xrWaitSwapchainImage(activeDepthLayerSwapchain, &waitInfo)) &&
				   dpIndex < viewsVec.size()){
					g.currentDepthLayerView = viewsVec[dpIndex];
					g.currentDepthLayerImage = dpIndex < imgsVec.size() ? imgsVec[dpIndex] : VK_NULL_HANDLE;
					g.currentDepthLayerTransferDst = canTransferDst;
				}
			}
		}
		g.frameRenderer(image.image, image.view, matrices, im2dWorld.m,
		                im2dDistance, headPos, headYaw, headQuat, eyeFovDeg,
		                eyePos, eyeQuat);
		const bool swUsed = g.currentSpaceWarpMotionView != VK_NULL_HANDLE &&
		                    g.currentSpaceWarpDepthView != VK_NULL_HANDLE &&
		                    g.spaceWarpRecordedByRenderer;
		const bool dlUsed = (g.currentDepthLayerView != VK_NULL_HANDLE ||
		                     g.currentDepthLayerImage != VK_NULL_HANDLE) &&
		                    g.depthLayerRecordedByRenderer;
		g.currentSpaceWarpMotionView = VK_NULL_HANDLE;
		g.currentSpaceWarpDepthView = VK_NULL_HANDLE;
		g.currentDepthLayerView = VK_NULL_HANDLE;
		g.currentDepthLayerImage = VK_NULL_HANDLE;
		g.currentDepthLayerTransferDst = false;
		g.currentFoveationView = VK_NULL_HANDLE;
		if(swMotionAcquired || swDepthAcquired){
			XrSwapchainImageReleaseInfo swRelease = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
			if(swMotionAcquired)
				xrReleaseSwapchainImage(g.spaceWarpMotionSwapchain, &swRelease);
			if(swDepthAcquired)
				xrReleaseSwapchainImage(g.spaceWarpDepthSwapchain, &swRelease);
			g.spaceWarpFrameSubmitted = swUsed;
		}
		if(dlDepthAcquired && activeDepthLayerSwapchain != XR_NULL_HANDLE){
			XrSwapchainImageReleaseInfo dlRelease = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
			xrReleaseSwapchainImage(activeDepthLayerSwapchain, &dlRelease);
			g.depthLayerFrameSubmitted = dlUsed;
		}
		if(!g.spaceWarpFrameSubmitted)
			g.spaceWarpHistoryValid = false;
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
        if(!MatchedProfile::benchmark)
            Desktop::Present(image.image,image.view,g.renderWidth,g.renderHeight,g.theaterMode ? androidgame::VrTheaterAspectRatio() : 0.f);
#endif

		XrSwapchainImageReleaseInfo releaseInfo = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
		xrReleaseSwapchainImage(g.swapchain, &releaseInfo);
		return true;
	}

#ifndef MIAMIVR_BRINGUP
	// Release builds deliberately do not allocate the standalone bring-up
	// depth/pipeline resources. android_main installs the librw callback before
	// the first frame; fail closed if that contract is ever broken instead of
	// dereferencing null Vulkan handles.
	XrSwapchainImageReleaseInfo releaseInfo = {
		XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
	xrReleaseSwapchainImage(g.swapchain, &releaseInfo);
	LOGE("release frame reached without an installed game renderer");
	return false;
#else
	vkWaitForFences(g.device, 1, &image.fence, VK_TRUE, UINT64_MAX);
	vkResetFences(g.device, 1, &image.fence);
	memcpy(image.uniformMapped, viewProj, sizeof(viewProj));

	VkCommandBufferBeginInfo beginInfo = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	vkResetCommandBuffer(image.commandBuffer, 0);
	vkBeginCommandBuffer(image.commandBuffer, &beginInfo);

	VkClearValue clears[2] = {};
	clears[0].color = { { 0.05f, 0.06f, 0.10f, 1.0f } };
	clears[1].depthStencil = { 1.0f, 0 };

	VkRenderPassBeginInfo passInfo = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
	passInfo.renderPass = g.renderPass;
	passInfo.framebuffer = image.framebuffer;
	passInfo.renderArea.extent = { g.renderWidth, g.renderHeight };
	passInfo.clearValueCount = 2;
	passInfo.pClearValues = clears;
	vkCmdBeginRenderPass(image.commandBuffer, &passInfo, VK_SUBPASS_CONTENTS_INLINE);

	VkViewport viewport = { 0.0f, 0.0f, (float)g.renderWidth, (float)g.renderHeight,
	                        0.0f, 1.0f };
	VkRect2D scissor = { { 0, 0 }, { g.renderWidth, g.renderHeight } };
	vkCmdSetViewport(image.commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(image.commandBuffer, 0, 1, &scissor);

	vkCmdBindPipeline(image.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipeline);
	vkCmdBindDescriptorSets(image.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        g.pipelineLayout, 0, 1, &image.descriptorSet, 0, nullptr);
	const VkDeviceSize offset = 0;
	vkCmdBindVertexBuffers(image.commandBuffer, 0, 1, &g.vertexBuffer, &offset);
	vkCmdBindIndexBuffer(image.commandBuffer, g.indexBuffer, 0, VK_INDEX_TYPE_UINT16);

	drawScene(image.commandBuffer);

	vkCmdEndRenderPass(image.commandBuffer);
	vkEndCommandBuffer(image.commandBuffer);

	VkSubmitInfo submit = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &image.commandBuffer;
	vkQueueSubmit(g.queue, 1, &submit, image.fence);

	XrSwapchainImageReleaseInfo releaseInfo = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
	xrReleaseSwapchainImage(g.swapchain, &releaseInfo);
	return true;
#endif
}

bool
requestPreferredDisplayRefreshRate(void)
{
	if(!g.hasRefreshRateExt || g.enumerateRefreshRates == nullptr ||
	   g.getRefreshRate == nullptr || g.requestRefreshRate == nullptr)
		return false;

	uint32_t count = 0;
	XrResult result =
		g.enumerateRefreshRates(g.session, 0, &count, nullptr);
	if(XR_FAILED(result) || count == 0){
		// Some Horizon OS builds return an empty rate list. Request the
		// target directly and let the runtime validate it; unsupported
		// values fail cleanly with DISPLAY_REFRESH_RATE_UNSUPPORTED.
		result = g.requestRefreshRate(g.session, g.targetRefreshRateHz);
		float actual = 0.0f;
		if(XR_SUCCEEDED(g.getRefreshRate(g.session, &actual)) &&
		   actual > 0.0f)
			g.currentRefreshRateHz = actual;
		LOGI("display refresh direct request %.1f Hz: result %d, "
		     "now %.1f Hz", g.targetRefreshRateHz, (int)result,
		     g.currentRefreshRateHz);
		return XR_SUCCEEDED(result);
	}

	std::vector<float> rates(count);
	result = g.enumerateRefreshRates(g.session, count, &count, rates.data());
	if(XR_FAILED(result)){
		LOGE("display refresh list failed: %d", (int)result);
		return false;
	}

	float target = rates[0];
	float targetDistance = fabsf(target - g.targetRefreshRateHz);
	for(uint32_t i = 0; i < count; i++){
		LOGI("display refresh offered[%u] = %.1f Hz", i, rates[i]);
		const float distance =
			fabsf(rates[i] - g.targetRefreshRateHz);
		if(distance < targetDistance){
			target = rates[i];
			targetDistance = distance;
		}
	}

	float before = 0.0f;
	const XrResult beforeResult = g.getRefreshRate(g.session, &before);
	result = g.requestRefreshRate(g.session, target);
	float after = 0.0f;
	const XrResult afterResult = g.getRefreshRate(g.session, &after);
	if(XR_SUCCEEDED(afterResult) && after > 0.0f)
		g.currentRefreshRateHz = after;
	else if(XR_SUCCEEDED(beforeResult) && before > 0.0f)
		g.currentRefreshRateHz = before;
	LOGI("display refresh request: current %.1f (%d), target %.1f, "
	     "result %d, immediate %.1f (%d)",
	     before, (int)beforeResult, target, (int)result,
	     after, (int)afterResult);
	if(XR_SUCCEEDED(result))
		g.targetRefreshRateHz = target;
	return XR_SUCCEEDED(result);
}

const char *
performanceModeName(int mode)
{
	switch(mode){
	case PERFORMANCE_MODE_AUTO: return "Auto";
	case PERFORMANCE_MODE_SUSTAINED_HIGH: return "SustainedHigh";
	case PERFORMANCE_MODE_BOOST: return "Boost";
	default: return "Unknown";
	}
}

const char *
performanceDomainName(XrPerfSettingsDomainEXT domain)
{
	switch(domain){
	case XR_PERF_SETTINGS_DOMAIN_CPU_EXT: return "CPU";
	case XR_PERF_SETTINGS_DOMAIN_GPU_EXT: return "GPU";
	default: return "unknown";
	}
}

const char *
performanceSubDomainName(XrPerfSettingsSubDomainEXT subDomain)
{
	switch(subDomain){
	case XR_PERF_SETTINGS_SUB_DOMAIN_COMPOSITING_EXT: return "compositing";
	case XR_PERF_SETTINGS_SUB_DOMAIN_RENDERING_EXT: return "rendering";
	case XR_PERF_SETTINGS_SUB_DOMAIN_THERMAL_EXT: return "thermal";
	default: return "unknown";
	}
}

static constexpr long long kPerformanceBoostDurationNs = 25LL * 1000000000LL;
static constexpr long long kPerformanceStepDownRetryNs = 1LL * 1000000000LL;

long long
monotonicTimeNs(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (long long)now.tv_sec * 1000000000LL + now.tv_nsec;
}

bool
setCpuPerformanceLevel(XrPerfSettingsLevelEXT level, const char *reason)
{
	if(!g.hasPerformanceSettingsExt || g.setPerformanceLevel == nullptr ||
	   g.session == XR_NULL_HANDLE || !g.running)
		return false;
	const XrResult result = g.setPerformanceLevel(
		g.session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, level);
	LOGI("OpenXR CPU performance %s: level=%d result=%d",
	     reason, (int)level, (int)result);
	if(XR_SUCCEEDED(result))
		g.cpuPerformanceHintSucceededThisSession = true;
	return XR_SUCCEEDED(result);
}

bool
setGpuPerformanceLevel(XrPerfSettingsLevelEXT level, const char *reason)
{
	if(!g.hasPerformanceSettingsExt || g.setPerformanceLevel == nullptr ||
	   g.session == XR_NULL_HANDLE || !g.running)
		return false;
	const XrResult result = g.setPerformanceLevel(
		g.session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, level);
	LOGI("OpenXR GPU performance %s: level=%d result=%d",
	     reason, (int)level, (int)result);
	if(XR_SUCCEEDED(result))
		g.gpuPerformanceHintSucceededThisSession = true;
	return XR_SUCCEEDED(result);
}

bool
applyGpuPerformanceMode(bool force)
{
	if(!g.hasPerformanceSettingsExt || g.setPerformanceLevel == nullptr ||
	   g.session == XR_NULL_HANDLE || !g.running)
		return false;
	const int requested = g.requestedGpuPerformanceMode;
	if(!force && g.activeGpuPerformanceMode == requested)
		return true;
	if(requested == PERFORMANCE_MODE_AUTO &&
	   !g.gpuPerformanceHintSucceededThisSession){
		g.activeGpuPerformanceMode = PERFORMANCE_MODE_AUTO;
		LOGI("OpenXR GPU performance Auto: no GPU hint issued");
		return true;
	}
	// OpenXR has no clear-hint operation. Returning to Auto after an explicit
	// request uses Sustained High until the next process/session restart.
	const XrPerfSettingsLevelEXT level =
		requested == PERFORMANCE_MODE_BOOST ?
			XR_PERF_SETTINGS_LEVEL_BOOST_EXT :
			XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT;
	const bool ok = setGpuPerformanceLevel(level,
		performanceModeName(requested));
	g.activeGpuPerformanceMode = ok ?
		(requested == PERFORMANCE_MODE_AUTO ?
		 PERFORMANCE_MODE_SUSTAINED_HIGH : requested) : -1;
	return ok;
}

void
finishPerformanceBoost(const char *reason, bool thermal)
{
	const bool wasBoostActive = g.cpuBoostActive;
	const int returnMode =
		g.boostReturnMode == PERFORMANCE_MODE_SUSTAINED_HIGH ?
			PERFORMANCE_MODE_SUSTAINED_HIGH : PERFORMANCE_MODE_AUTO;
	const bool steppedDown = setCpuPerformanceLevel(
		XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT, reason);
	g.requestedPerformanceMode = returnMode;
	if(thermal)
		g.boostThermallyBlocked = true;
	if(steppedDown){
		g.activePerformanceMode = PERFORMANCE_MODE_SUSTAINED_HIGH;
		g.cpuBoostActive = false;
		g.boostExpiryDisplayTime = 0;
		g.boostExpiryMonotonicNs = 0;
		LOGW("OpenXR CPU Boost ended (%s); requested mode restored to %s%s",
		     reason, performanceModeName(returnMode),
		     thermal ? "; Boost blocked until a new session" : "");
	}else if(wasBoostActive){
		// A transient runtime failure must not leave the last accepted Boost
		// hint active indefinitely. Keep the expiry pump armed and retry the
		// safe level at a low rate instead of spamming the OpenXR call.
		g.activePerformanceMode = PERFORMANCE_MODE_BOOST;
		g.cpuBoostActive = true;
		g.boostExpiryDisplayTime = g.predictedDisplayTime > 0 ?
			g.predictedDisplayTime + kPerformanceStepDownRetryNs : 0;
		g.boostExpiryMonotonicNs =
			monotonicTimeNs() + kPerformanceStepDownRetryNs;
		LOGW("OpenXR CPU Boost step-down failed (%s); retrying in one second",
		     reason);
	}else{
		g.activePerformanceMode = -1;
		g.cpuBoostActive = false;
		g.boostExpiryDisplayTime = 0;
		g.boostExpiryMonotonicNs = 0;
	}
}

// CPU-only on purpose. Traffic/render submission is CPU-bound; touching the
// GPU policy would add heat without addressing the measured bottleneck.
bool
applyPerformanceMode(bool force)
{
	if(!g.hasPerformanceSettingsExt || g.setPerformanceLevel == nullptr ||
	   g.session == XR_NULL_HANDLE || !g.running)
		return false;

	const int requested = g.requestedPerformanceMode;
	if(requested == PERFORMANCE_MODE_AUTO){
		if(!g.cpuPerformanceHintSucceededThisSession){
			g.activePerformanceMode = PERFORMANCE_MODE_AUTO;
			if(!g.performanceAutoLogged){
				LOGI("OpenXR performance mode Auto: no CPU hint issued");
				g.performanceAutoLogged = true;
			}
			return true;
		}

		// XR_EXT_performance_settings has no clear/default call. After any
		// successful CPU hint, Auto therefore means the safe sustained level
		// until the next session restores the runtime's untouched policy.
		const bool ok = setCpuPerformanceLevel(
			XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT,
			"Auto safe fallback");
		if(ok){
			g.activePerformanceMode = PERFORMANCE_MODE_SUSTAINED_HIGH;
			g.cpuBoostActive = false;
			g.boostExpiryDisplayTime = 0;
			g.boostExpiryMonotonicNs = 0;
		}else if(g.cpuBoostActive){
			// Preserve the retry pump if this Auto request is the return path
			// from a Boost whose first safe-level request was rejected.
			g.activePerformanceMode = PERFORMANCE_MODE_BOOST;
			g.boostExpiryDisplayTime = g.predictedDisplayTime > 0 ?
				g.predictedDisplayTime + kPerformanceStepDownRetryNs : 0;
			g.boostExpiryMonotonicNs =
				monotonicTimeNs() + kPerformanceStepDownRetryNs;
		}else
			g.activePerformanceMode = -1;
		if(!force)
			LOGW("OpenXR performance Auto requested after a CPU hint; "
			     "full runtime default returns after application restart");
		return ok;
	}

	if(requested == PERFORMANCE_MODE_BOOST && g.boostThermallyBlocked){
		LOGW("OpenXR CPU Boost rejected: thermally blocked until a new session");
		g.requestedPerformanceMode = g.boostReturnMode;
		return false;
	}
	if(requested == PERFORMANCE_MODE_BOOST && g.cpuBoostActive &&
	   g.boostExpiryMonotonicNs > 0 &&
	   monotonicTimeNs() >= g.boostExpiryMonotonicNs){
		finishPerformanceBoost("25 second timeout", false);
		return true;
	}
	if(!force && g.activePerformanceMode == requested)
		return true;

	const XrPerfSettingsLevelEXT cpuLevel =
		requested == PERFORMANCE_MODE_BOOST ?
			XR_PERF_SETTINGS_LEVEL_BOOST_EXT :
			XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT;
	const bool ok = setCpuPerformanceLevel(
		cpuLevel, performanceModeName(requested));
	if(!ok){
		g.activePerformanceMode = -1;
		return false;
	}
	g.activePerformanceMode = requested;
	if(requested == PERFORMANCE_MODE_BOOST){
		// Reasserting the hint after READY/FOCUSED must never extend the 25 s
		// diagnostic window.
		if(!g.cpuBoostActive){
			g.cpuBoostActive = true;
			g.boostExpiryMonotonicNs =
				monotonicTimeNs() + kPerformanceBoostDurationNs;
			g.boostExpiryDisplayTime = g.predictedDisplayTime > 0 ?
				g.predictedDisplayTime + kPerformanceBoostDurationNs : 0;
			LOGI("OpenXR CPU Boost armed for at most 25 seconds");
		}
	}else{
		g.cpuBoostActive = false;
		g.boostExpiryDisplayTime = 0;
		g.boostExpiryMonotonicNs = 0;
	}
	return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Public interface
// ---------------------------------------------------------------------------

bool
create(android_app *app)
{
	// create() is called by gameThreadMain, the single thread which performs
	// both CGame::Step and render submission. gettid supplies the kernel TID
	// required by XR_KHR_android_thread_settings (not pthread_t).
#ifdef __ANDROID__
	g.applicationMainThreadId = (uint32_t)syscall(SYS_gettid);
#elif defined(_WIN32)
    g.applicationMainThreadId = GetCurrentThreadId();
#else
    g.applicationMainThreadId = 0; // Only the Android extension consumes a kernel TID.
#endif
	LOGI("OpenXR application-main candidate tid=%u (game/render thread)",
	     g.applicationMainThreadId);
	platform::setCheckpoint("xr/loader");
	if(!initialiseLoader(app)) return false;
	platform::setCheckpoint("xr/instance");
	if(!createInstance(app)) return false;
	platform::setCheckpoint("xr/vulkan");
	if(!createVulkan()) return false;
	platform::setCheckpoint("xr/session");
	if(!createSession()) return false;
	// Action sets must be attached before the first xrSyncActions and can
	// never be attached twice, so this belongs here rather than in the frame
	// loop.
	platform::setCheckpoint("xr/actions");
	if(!createActions()) return false;
	platform::setCheckpoint("xr/swapchain");
	if(!createSwapchain()) return false;
	g.activeRenderWidth = g.renderWidth;
	g.activeRenderHeight = g.renderHeight;
	VrDynamicResolution::Reset(g.drsState, g.renderWidth, g.renderHeight);
	// The full game renderer only needs the OpenXR colour views and this
	// command pool (the latter also uploads the debug/menu quad). Keep the
	// large two-eye depth image and the rest of the standalone bring-up
	// renderer out of release builds so they do not compete with librw's own
	// full-resolution scene/depth allocations during startup.
	platform::setCheckpoint("xr/views");
	if(!createSwapchainImageViews()) return false;
#ifdef MIAMIVR_BRINGUP
	if(!createDepthBuffer()) return false;
	if(!createRenderPass()) return false;
	if(!createPipeline()) return false;
	if(!createPerImageBringupResources()) return false;

	if(!uploadThroughHostBuffer(kCubeVertices, sizeof(kCubeVertices),
	                            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
	                            &g.vertexBuffer, &g.vertexMemory))
		return false;
	if(!uploadThroughHostBuffer(kCubeIndices, sizeof(kCubeIndices),
	                            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
	                            &g.indexBuffer, &g.indexMemory))
		return false;
#else
	LOGI("release renderer bootstrap: standalone full-resolution depth/pipeline skipped");
#endif

	LOGI("OpenXR/Vulkan session ready");
	return true;
}

bool
getContext(GraphicsContext *out)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive){
		if(out == nullptr)
			return false;
		*out = RenderDebug::sessionGraphics;
		return out->device != VK_NULL_HANDLE;
	}
#endif
	if(out == nullptr || g.device == VK_NULL_HANDLE)
		return false;
	out->instance = g.vkInstance;
	out->physicalDevice = g.physicalDevice;
	out->device = g.device;
	out->fragmentStoresAndAtomicsEnabled = g.fragmentStoresAndAtomicsEnabled;
	out->fragmentDensityMapEnabled = g.foveationSwapchainReady;
	out->fragmentShadingRateEnabled = g.fragmentShadingRateEnabled;
	out->vrsLayered = g.vrsLayered;
	out->vrsTexelWidth = g.vrsTexelWidth;
	out->vrsTexelHeight = g.vrsTexelHeight;
	out->bindlessTexturesEnabled = g.bindlessTexturesEnabled;
	out->enabledFeatures = g.enabledFeatures;
	out->maxSamplerAnisotropy = g.maxSamplerAnisotropy;
	out->queue = g.queue;
	out->queueFamilyIndex = g.queueFamily;
	out->transferQueue = g.transferQueue;
	out->transferQueueFamilyIndex = g.transferQueueFamily;
	out->hasDedicatedTransferQueue = g.hasDedicatedTransferQueue;
	out->width = g.renderWidth;
	out->height = g.renderHeight;
	out->renderScaleEffectivePercent = g.renderScaleEffectivePercent;
	out->viewCount = 2;
	out->colourFormat = g.attachmentFormat;
	return true;
}

bool writeQuestProfile(const char *path)
{
	auto &v=MatchedProfile::captured;
	v["schema"]=1;
#ifdef __ANDROID__
	char model[PROP_VALUE_MAX]{}; __system_property_get("ro.product.model",model);
	v["quest3"]=strcmp(model,"Quest 3")==0 ? 1 : 0;
#else
	v["quest3"]=MatchedProfile::active ? 1 : 0;
#endif
	v["width"]=g.renderWidth; v["height"]=g.renderHeight;
	v["scale"]=g.renderScaleEffectivePercent;
	float measuredRefresh=0;
	v["hz"]=(g.hasRefreshRateExt && g.getRefreshRate &&
		XR_SUCCEEDED(g.getRefreshRate(g.session,&measuredRefresh)) &&
		std::isfinite(measuredRefresh) && measuredRefresh>0) ? measuredRefresh : 0;
	v["anisotropy"]=g.enabledFeatures.samplerAnisotropy;
	v["atomics"]=g.enabledFeatures.fragmentStoresAndAtomics;
	v["bc"]=g.enabledFeatures.textureCompressionBC;
	v["astc"]=g.enabledFeatures.textureCompressionASTC_LDR;
	v["etc2"]=g.enabledFeatures.textureCompressionETC2;
	v["max_anisotropy"]=g.maxSamplerAnisotropy;
	if(MatchedProfile::active) {
		// Unsupported mobile compression uses the existing decoded fallback;
		// the effective feature difference is separately reported, never hidden.
		v["astc"]=MatchedProfile::requested.at("astc");
		v["etc2"]=MatchedProfile::requested.at("etc2");
		for(const auto &entry:MatchedProfile::requested)
			if(entry.first.rfind("eye",0)==0) v[entry.first]=entry.second;
	}
	return MatchedProfile::Save(path);
}

bool
getRenderScaleStatus(RenderScaleStatus *out)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive){
		if(out == nullptr)
			return false;
		*out = {};
		out->requestedPercent = out->selectedPresetPercent = 100;
		out->effectivePercent = 100;
		out->actualWidth = out->recommendedWidth = RenderDebug::sessionGraphics.width;
		out->actualHeight = out->recommendedHeight = RenderDebug::sessionGraphics.height;
		return true;
	}
#endif
	if(out == nullptr || g.renderWidth == 0 || g.renderHeight == 0)
		return false;
	out->requestedPercent = g.renderScaleRequestedPercent;
	out->selectedPresetPercent = g.renderScaleSelectedPresetPercent;
	out->effectivePercent = g.renderScaleEffectivePercent;
	out->recommendedWidth = g.renderScaleRecommendedWidth;
	out->recommendedHeight = g.renderScaleRecommendedHeight;
	out->actualWidth = g.renderWidth;
	out->actualHeight = g.renderHeight;
	out->runtimeMaxWidth = g.renderScaleRuntimeMaxWidth;
	out->runtimeMaxHeight = g.renderScaleRuntimeMaxHeight;
	out->fallbackReason = g.renderScaleFallbackReason;
	out->previousFallbackRequestedPercent =
		g.previousRenderScaleFallbackRequestedPercent;
	out->previousFallbackPercent = g.previousRenderScaleFallbackPercent;
	out->previousFallbackReason = g.previousRenderScaleFallbackReason;
	return true;
}

const char *
getRenderScaleFallbackReasonName(int reason)
{
	switch(reason){
	case RENDER_SCALE_FALLBACK_NONE:
		return "NONE";
	case RENDER_SCALE_FALLBACK_RUNTIME_LIMIT:
		return "RUNTIME LIMIT";
	case RENDER_SCALE_FALLBACK_SWAPCHAIN_ALLOCATION:
		return "SWAPCHAIN ALLOCATION";
	case RENDER_SCALE_FALLBACK_GAME_RENDERER_ALLOCATION:
		return "GAME RENDERER ALLOCATION";
	default:
		return "UNKNOWN";
	}
}

void
confirmRenderScaleRendererReady(void)
{
	// Do not clear a current fallback, and keep the most recent recovery note
	// visible while running at the conservative 100% value chosen for it.
	if(g.renderScaleFallbackReason != RENDER_SCALE_FALLBACK_NONE ||
	   g.renderScaleRequestedPercent <= 100 ||
	   g.previousRenderScaleFallbackReason == RENDER_SCALE_FALLBACK_NONE)
		return;

	char settingsPath[512];
	snprintf(settingsPath, sizeof(settingsPath), "%s/vr_settings.ini",
		platform::configurationRoot());
	const bool cleared =
		WritePrivateProfileStringA("VR", "RenderScaleLastFallbackRequest",
			"0", settingsPath) &&
		WritePrivateProfileStringA("VR", "RenderScaleLastFallbackPercent",
			"0", settingsPath) &&
		WritePrivateProfileStringA("VR", "RenderScaleLastFallbackReason",
			"0", settingsPath);
	if(cleared){
		LOGI("complete renderer confirmed at %.2f%%; cleared old fallback history",
		     g.renderScaleEffectivePercent);
		g.previousRenderScaleFallbackRequestedPercent = 0;
		g.previousRenderScaleFallbackPercent = 0;
		g.previousRenderScaleFallbackReason = RENDER_SCALE_FALLBACK_NONE;
	}else
		LOGW("complete renderer succeeded but fallback history could not be cleared");
}

void
setPerformanceMetricsEnabled(bool enabled)
{
	if(!g.hasPerformanceMetricsExt || g.session == XR_NULL_HANDLE ||
	   g.setPerformanceMetricsState == nullptr)
		return;
	if(g.performanceMetricsEnabled == enabled)
		return;

	XrPerformanceMetricsStateMETA state = {
		XR_TYPE_PERFORMANCE_METRICS_STATE_META };
	state.enabled = enabled ? XR_TRUE : XR_FALSE;
	const XrResult result =
		g.setPerformanceMetricsState(g.session, &state);
	if(XR_SUCCEEDED(result)){
		g.performanceMetricsEnabled = enabled;
		g.appCpuFrameTimeValid = false;
		g.appGpuFrameTimeValid = false;
		LOGI("XR_META performance metrics %s",
		     enabled ? "enabled" : "disabled");
	}else
		LOGE("xrSetPerformanceMetricsStateMETA(%d) failed: %d",
		     enabled ? 1 : 0, (int)result);
}

bool
getPerformanceMetrics(PerformanceMetrics *out)
{
	if(out == nullptr)
		return false;
	out->appCpuFrameMs = g.appCpuFrameTimeMs;
	out->appGpuFrameMs = g.appGpuFrameTimeMs;
	out->displayRefreshRateHz = g.currentRefreshRateHz;
	out->appCpuFrameValid = g.performanceMetricsEnabled &&
		g.appCpuFrameTimeValid;
	out->appGpuFrameValid = g.performanceMetricsEnabled &&
		g.appGpuFrameTimeValid;
	return g.hasPerformanceMetricsExt;
}

long long
getPredictedDisplayTimeNs(void)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive)
		return RenderDebug::sessionTime;
#endif
	return g.lastPredictedDisplayTimeNs;
}

void
setDebugOverlay(const unsigned char *rgba, int width, int height,
                const unsigned char *recordingRgba)
{
	const bool validSize =
		rgba != nullptr && width > 0 && height > 0 &&
		width <= g.debugWidth && height <= kDebugMenuHeight;
	const bool wasVisible = g.debugVisible;
	const bool wantsRecording = recordingRgba != nullptr;
	const bool sameContentSize =
		(validSize ? width : 0) == g.debugContentWidth &&
		(validSize ? height : 0) == g.debugContentHeight &&
		g.recordingVisible == wantsRecording;
	g.debugVisible = validSize;
	if(!wantsRecording) g.recordingVisible = false;
	if((!validSize && !wantsRecording) || g.debugSwapchain == XR_NULL_HANDLE ||
	   g.commandPool == VK_NULL_HANDLE)
		return;
	// The compact profiler changes slowly and its old implementation uploaded
	// 256 KiB through a separate queue submit + CPU fence wait every frame.
	// That measurement perturbed the workload it was meant to observe. Keep
	// full 1024x768 menus frame-responsive, but refresh compact diagnostics at
	// 2 Hz (10 Hz while the recording timer is active). Visibility and size
	// transitions always upload immediately. The
	// Uploads are submitted asynchronously below. A slower refresh still keeps
	// the diagnostic probe out of nearly every timing window.
	const bool compact = !validSize || width <= 512;
	const XrTime now = g.predictedDisplayTime;
	const XrTime compactInterval = wantsRecording ? (XrTime)100000000 : (XrTime)500000000;
	if(compact && wasVisible == validSize && sameContentSize &&
	   g.lastCompactDebugUploadTime != 0 && now != 0 &&
	   now-g.lastCompactDebugUploadTime < compactInterval)
		return;
	const VkDeviceSize capacity =
		(VkDeviceSize)g.debugWidth * g.debugHeight * 4;
	if(g.debugStaging == VK_NULL_HANDLE){
		if(!createBuffer(capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &g.debugStaging, &g.debugStagingMemory))
			return;
		if(vkMapMemory(g.device, g.debugStagingMemory, 0, capacity, 0,
		               &g.debugStagingMapped) != VK_SUCCESS)
			return;

		VkCommandBufferAllocateInfo commandInfo = {};
		commandInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		commandInfo.commandPool = g.commandPool;
		commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		commandInfo.commandBufferCount = 1;
		vkAllocateCommandBuffers(g.device, &commandInfo, &g.debugCommand);
		VkFenceCreateInfo fenceInfo = {};
		fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
		vkCreateFence(g.device, &fenceInfo, nullptr, &g.debugFence);
	}
	if(g.debugStagingMapped == nullptr || g.debugCommand == VK_NULL_HANDLE)
		return;

	// Never stop the game thread for the profiler/settings quad. The previous
	// upload normally completes long before the next compact refresh; a large
	// menu may need to skip one update on a busy frame, which is preferable to
	// missing an immersive display frame.
	if(g.debugSubmissionPending){
		const VkResult status = vkGetFenceStatus(g.device, g.debugFence);
		if(status == VK_NOT_READY)
			return;
		if(status != VK_SUCCESS){
			LOGE("debug overlay fence status failed: %d", (int)status);
			return;
		}
		g.debugSubmissionPending = false;
	}

	if(compact)
		g.lastCompactDebugUploadTime = now;
	g.debugContentWidth = validSize ? width : 0;
	g.debugContentHeight = validSize ? height : 0;
	const VkDeviceSize contentSize =
		(VkDeviceSize)g.debugContentWidth * g.debugContentHeight * 4;
	if(validSize) memcpy(g.debugStagingMapped, rgba, (size_t)contentSize);
	if(wantsRecording) memcpy((unsigned char *)g.debugStagingMapped+contentSize,
		recordingRgba, kRecordingHudWidth*kRecordingHudHeight*4);

	uint32_t imageIndex = 0;
	XrSwapchainImageAcquireInfo acquireInfo = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
	if(XR_FAILED(xrAcquireSwapchainImage(g.debugSwapchain, &acquireInfo, &imageIndex)))
		return;
	XrSwapchainImageWaitInfo waitInfo = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
	waitInfo.timeout = XR_INFINITE_DURATION;
	XrSwapchainImageReleaseInfo releaseInfo = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
	if(XR_FAILED(xrWaitSwapchainImage(g.debugSwapchain, &waitInfo))){
		xrReleaseSwapchainImage(g.debugSwapchain, &releaseInfo);
		return;
	}

	VkCommandBufferBeginInfo begin = {};
	begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	vkResetCommandBuffer(g.debugCommand, 0);
	vkBeginCommandBuffer(g.debugCommand, &begin);

	VkImageMemoryBarrier barrier = {};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = g.debugImages[imageIndex];
	barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	barrier.subresourceRange.levelCount = 1;
	barrier.subresourceRange.layerCount = 1;
	barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	vkCmdPipelineBarrier(g.debugCommand, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
	                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
	                     0, nullptr, 1, &barrier);

	VkBufferImageCopy regions[2] = {};
	uint32_t regionCount = 0;
	if(validSize){
		VkBufferImageCopy &region = regions[regionCount++];
		region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		region.imageSubresource.layerCount = 1;
		region.imageExtent = {(uint32_t)g.debugContentWidth,(uint32_t)g.debugContentHeight,1};
	}
	if(wantsRecording){
		VkBufferImageCopy &region = regions[regionCount++];
		region.bufferOffset = contentSize;
		region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		region.imageSubresource.layerCount = 1;
		region.imageOffset.y = kDebugMenuHeight;
		region.imageExtent = {kRecordingHudWidth,kRecordingHudHeight,1};
	}
	vkCmdCopyBufferToImage(g.debugCommand, g.debugStaging,
	                       g.debugImages[imageIndex],
	                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, regionCount, regions);

	barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	vkCmdPipelineBarrier(g.debugCommand, VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr,
	                     0, nullptr, 1, &barrier);

	vkEndCommandBuffer(g.debugCommand);
	VkSubmitInfo submit = {};
	submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &g.debugCommand;
	vkResetFences(g.device, 1, &g.debugFence);
	const VkResult submitted =
		vkQueueSubmit(g.queue, 1, &submit, g.debugFence);
	g.debugSubmissionPending = submitted == VK_SUCCESS;
	if(submitted == VK_SUCCESS) g.recordingVisible = wantsRecording;
	if(submitted != VK_SUCCESS)
		LOGE("debug overlay submit failed: %d", (int)submitted);

	xrReleaseSwapchainImage(g.debugSwapchain, &releaseInfo);
}

void
setFrameRenderer(FrameRenderer renderer)
{
	g.frameRenderer = renderer;
}

bool
isReplayForwardViewActive(void)
{
	return g.replayForwardViewActive;
}

void
setTheaterMode(bool enabled)
{
	g.theaterMode = enabled;
	if(!enabled){
		g.theaterAnchor = {};
	}
}

void
getInput(ControllerInput *out)
{
	if(out != nullptr){
		if(g.inputSynced && g.sessionState == XR_SESSION_STATE_FOCUSED){
			*out = g.input;
		}else{
			*out = ControllerInput{};
			out->detectedController = g.detectedController;
			out->detectedControllerKnown = g.detectedControllerKnown;
		}
	}
}

const char *
getActiveInteractionProfilePath(void)
{
	return g.activeInteractionProfilePath;
}

void
setInputContext(int context)
{
	if(context < INPUT_CONTEXT_ON_FOOT || context > INPUT_CONTEXT_MENU)
		context = INPUT_CONTEXT_ON_FOOT;
	g.inputContext = context;
}

int
getInputContext(void)
{
	return g.inputContext;
}

void
setHandTrackingInputEnabled(bool enabled)
{
	g.handTrackingInputEnabled = enabled;
}

bool
getHandTrackingInputEnabled(void)
{
	return g.handTrackingInputEnabled;
}

void
setPreferredDisplayRefreshRate(float hz)
{
	if(hz < 60.0f || hz > 144.0f ||
	   fabsf(hz - g.targetRefreshRateHz) < 0.5f)
		return;
	g.targetRefreshRateHz = hz;
	// Re-arm the retry pump in renderFrame; it re-requests on the next
	// focused frame and keeps retrying until the display confirms.
	g.refreshRateRetryCount = 0;
	g.nextRefreshRateRetryTime = 0;
	if(g.session != XR_NULL_HANDLE && g.sessionState == XR_SESSION_STATE_FOCUSED)
		requestPreferredDisplayRefreshRate();
	LOGI("display refresh target set to %.1f Hz", hz);
}

int
getSupportedDisplayRefreshRates(float *outRates, int maxRates)
{
	if(g.session == XR_NULL_HANDLE || !g.hasRefreshRateExt ||
	   g.enumerateRefreshRates == nullptr || outRates == nullptr || maxRates <= 0)
		return 0;

	uint32_t count = 0;
	XrResult result = g.enumerateRefreshRates(g.session, 0, &count, nullptr);
	if(XR_FAILED(result) || count == 0)
		return 0;

	std::vector<float> rates(count);
	result = g.enumerateRefreshRates(g.session, count, &count, rates.data());
	if(XR_FAILED(result))
		return 0;

	int copyCount = (int)count < maxRates ? (int)count : maxRates;
	for(int i = 0; i < copyCount; i++)
		outRates[i] = rates[i];
	return copyCount;
}

void
setPerformanceMode(int mode)
{
	if(mode < PERFORMANCE_MODE_AUTO || mode > PERFORMANCE_MODE_BOOST){
		LOGW("invalid OpenXR performance mode %d; using Auto", mode);
		mode = PERFORMANCE_MODE_AUTO;
	}
	if(mode == PERFORMANCE_MODE_BOOST && g.boostThermallyBlocked){
		LOGW("OpenXR CPU Boost request rejected: thermally blocked until restart");
		return;
	}
	if(mode == PERFORMANCE_MODE_BOOST &&
	   g.requestedPerformanceMode != PERFORMANCE_MODE_BOOST)
		g.boostReturnMode =
			g.requestedPerformanceMode == PERFORMANCE_MODE_SUSTAINED_HIGH ?
				PERFORMANCE_MODE_SUSTAINED_HIGH : PERFORMANCE_MODE_AUTO;
	const bool changed = g.requestedPerformanceMode != mode;
	g.requestedPerformanceMode = mode;
	if(changed)
		LOGI("OpenXR performance mode requested: %s",
		     performanceModeName(mode));
	// Safe before create/session startup: the value remains pending and the
	// READY/FOCUSED event paths apply it once the session is usable.
	if(g.session != XR_NULL_HANDLE && g.running)
		applyPerformanceMode(false);
}

int
getPerformanceMode(void)
{
	return g.requestedPerformanceMode;
}

void
setGpuPerformanceMode(int mode)
{
	if(mode < PERFORMANCE_MODE_AUTO || mode > PERFORMANCE_MODE_BOOST){
		LOGW("invalid OpenXR GPU performance mode %d; using Sustained High", mode);
		mode = PERFORMANCE_MODE_SUSTAINED_HIGH;
	}
	const bool changed = g.requestedGpuPerformanceMode != mode;
	g.requestedGpuPerformanceMode = mode;
	if(changed)
		LOGI("OpenXR GPU performance mode requested: %s",
		     performanceModeName(mode));
	if(g.session != XR_NULL_HANDLE && g.running)
		applyGpuPerformanceMode(false);
}

int
getGpuPerformanceMode(void)
{
	return g.requestedGpuPerformanceMode;
}

int
getActiveGpuPerformanceMode(void)
{
	return g.activeGpuPerformanceMode;
}

bool
isPerformanceModeSupported(void)
{
	return g.hasPerformanceSettingsExt && g.setPerformanceLevel != nullptr;
}

bool
isPerformanceBoostBlocked(void)
{
	return g.boostThermallyBlocked;
}

int
getActivePerformanceMode(void)
{
	return g.activePerformanceMode;
}

void
setFoveationLevel(int level)
{
	if(level < FOVEATION_LEVEL_OFF)
		level = FOVEATION_LEVEL_OFF;
	if(level >= FOVEATION_LEVEL_COUNT)
		level = FOVEATION_LEVEL_COUNT - 1;
	g.requestedFoveationLevel = level;
	if(!g.foveationSwapchainReady || g.session == XR_NULL_HANDLE ||
	   g.swapchain == XR_NULL_HANDLE || !g.createFoveationProfile ||
	   !g.destroyFoveationProfile || !g.updateSwapchain)
		return;
	XrFoveationLevelProfileCreateInfoFB levelInfo = {
		XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB };
	levelInfo.verticalOffset = 0.0f;
	levelInfo.dynamic = level == FOVEATION_LEVEL_DYNAMIC ?
		XR_FOVEATION_DYNAMIC_LEVEL_ENABLED_FB :
		XR_FOVEATION_DYNAMIC_DISABLED_FB;
	switch(level){
	case FOVEATION_LEVEL_LOW:
		levelInfo.level = XR_FOVEATION_LEVEL_LOW_FB;
		break;
	case FOVEATION_LEVEL_MEDIUM:
		levelInfo.level = XR_FOVEATION_LEVEL_MEDIUM_FB;
		break;
	case FOVEATION_LEVEL_HIGH:
	case FOVEATION_LEVEL_DYNAMIC:
		levelInfo.level = XR_FOVEATION_LEVEL_HIGH_FB;
		break;
	default:
		levelInfo.level = XR_FOVEATION_LEVEL_NONE_FB;
		break;
	}
	XrFoveationProfileCreateInfoFB profileInfo = {
		XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB };
	XrFoveationEyeTrackedProfileCreateInfoMETA eyeTrackedInfo = {
		XR_TYPE_FOVEATION_EYE_TRACKED_PROFILE_CREATE_INFO_META };
	const bool tryEyeTracked =
		g.eyeTrackedFoveationSupported &&
		g.fragmentDensityMapDynamicEnabled &&
		g.eyeTrackedFoveationEnabled &&
		level != FOVEATION_LEVEL_OFF;
	if(tryEyeTracked)
		levelInfo.next = &eyeTrackedInfo;
	profileInfo.next = &levelInfo;
	XrFoveationProfileFB profile = XR_NULL_HANDLE;
	bool usedEyeTracked = tryEyeTracked;
	XrResult createRes = g.createFoveationProfile(g.session, &profileInfo, &profile);
	if((XR_FAILED(createRes) || profile == XR_NULL_HANDLE) && tryEyeTracked){
		LOGW("eye-tracked foveation profile rejected (%d); falling back to fixed/dynamic", (int)createRes);
		levelInfo.next = nullptr;
		usedEyeTracked = false;
		profile = XR_NULL_HANDLE;
		createRes = g.createFoveationProfile(g.session, &profileInfo, &profile);
	}
	if(XR_FAILED(createRes) || profile == XR_NULL_HANDLE){
		LOGW("xrCreateFoveationProfileFB(level=%d) failed: %d", level, (int)createRes);
		return;
	}
	XrSwapchainStateFoveationFB state = { XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB };
	state.flags = 0;
	state.profile = profile;
	const XrResult updateRes = g.updateSwapchain(
		g.swapchain, (const XrSwapchainStateBaseHeaderFB *)&state);
	g.destroyFoveationProfile(profile);
	if(XR_FAILED(updateRes))
		LOGW("xrUpdateSwapchainFB(foveation level=%d) failed: %d", level, (int)updateRes);
	else
		LOGI("OpenXR foveation updated: level=%d (dynamic=%d, eyeTracked=%d)",
		     level, level == FOVEATION_LEVEL_DYNAMIC ? 1 : 0, usedEyeTracked ? 1 : 0);
}

int
getFoveationLevel(void)
{
	return g.requestedFoveationLevel;
}

bool
isFoveationSupported(void)
{
	return g.foveationSwapchainReady || g.fragmentShadingRateEnabled;
}

VkImageView
getCurrentFoveationView(void)
{
	return g.currentFoveationView;
}

bool
isEyeTrackedFoveationSupported(void)
{
	const bool metaFdm = g.foveationSwapchainReady && g.eyeTrackedFoveationSupported &&
	                     g.fragmentDensityMapDynamicEnabled;
	const bool extGaze = g.eyeGazeSupported && g.eyeGazeSpace != XR_NULL_HANDLE &&
	                     g.viewSpace != XR_NULL_HANDLE;
	return metaFdm || extGaze;
}

void
setEyeTrackedFoveationEnabled(bool enabled)
{
	if(g.eyeTrackedFoveationEnabled != enabled){
		g.eyeTrackedFoveationEnabled = enabled;
		setFoveationLevel(g.requestedFoveationLevel);
	}
}

bool
getEyeTrackedFoveationEnabled(void)
{
	return g.eyeTrackedFoveationEnabled;
}

bool
getEyeTrackedFoveationCenter(float outCenterNorm[2][2])
{
	if(!outCenterNorm || !g.eyeTrackedFoveationEnabled || g.session == XR_NULL_HANDLE)
		return false;

	// Prefer Meta eye-tracked FDM state when active on Quest Pro / Horizon OS.
	if(g.foveationSwapchainReady && g.eyeTrackedFoveationSupported &&
	   g.fragmentDensityMapDynamicEnabled && g.getFoveationEyeTrackedState){
		XrFoveationEyeTrackedStateMETA state = { XR_TYPE_FOVEATION_EYE_TRACKED_STATE_META };
		if(XR_SUCCEEDED(g.getFoveationEyeTrackedState(g.session, &state)) &&
		   (state.flags & XR_FOVEATION_EYE_TRACKED_STATE_VALID_BIT_META) != 0){
			for(int eye = 0; eye < 2; ++eye){
				outCenterNorm[eye][0] = 0.5f + 0.5f * state.foveationCenter[eye].x;
				outCenterNorm[eye][1] = 0.5f - 0.5f * state.foveationCenter[eye].y;
			}
			return true;
		}
	}

	// Cross-vendor XR_EXT_eye_gaze_interaction fallback (PCVR eye-tracked HMDs & VRS).
	if(g.eyeGazeSupported && g.eyeGazeSpace != XR_NULL_HANDLE &&
	   g.viewSpace != XR_NULL_HANDLE && g.predictedDisplayTime != 0){
		XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
		if(XR_SUCCEEDED(xrLocateSpace(g.eyeGazeSpace, g.viewSpace,
		                              g.predictedDisplayTime, &loc)) &&
		   (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0){
			const float q[4] = {
				loc.pose.orientation.x, loc.pose.orientation.y,
				loc.pose.orientation.z, loc.pose.orientation.w
			};
			float rawUv[2][2];
			if(VrEyeGaze::ProjectGazeQuatToStereoUv(q, g.currentEyeFovTanLrtb, rawUv)){
				if(!g.hasSmoothedEyeGaze){
					memcpy(g.smoothedEyeGazeUv, rawUv, sizeof(rawUv));
					g.hasSmoothedEyeGaze = true;
				}else{
					VrEyeGaze::SmoothUv(g.smoothedEyeGazeUv[0], rawUv[0]);
					VrEyeGaze::SmoothUv(g.smoothedEyeGazeUv[1], rawUv[1]);
				}
				memcpy(outCenterNorm, g.smoothedEyeGazeUv, sizeof(rawUv));
				return true;
			}
		}
	}
	return false;
}

bool
isUserPresent(void)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive)
		return true;
#endif
	return !g.userPresenceSupported || g.userPresent;
}

bool
isSessionFocused(void)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive)
		return true;
#endif
	return g.sessionState == XR_SESSION_STATE_FOCUSED;
}

void
setLateLatchEnabled(bool enabled)
{
	g.lateLatchEnabled = enabled;
}

bool
getLateLatchEnabled(void)
{
	return g.lateLatchEnabled;
}

bool
queryLateLatchPose(float outViewProj[2][16], float outIm2dWorld[16],
                   float outHeadPos[3])
{
	if(!g.lateLatchEnabled || !g.inImmersiveFrame ||
	   g.session == XR_NULL_HANDLE || g.frameSubmitSpace == XR_NULL_HANDLE ||
	   g.predictedDisplayTime == 0 || !outViewProj)
		return false;

	XrViewState state = { XR_TYPE_VIEW_STATE };
	XrViewLocateInfo info = { XR_TYPE_VIEW_LOCATE_INFO };
	info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
	info.displayTime = g.predictedDisplayTime;
	info.space = g.frameSubmitSpace;
	XrView fresh[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
	uint32_t count = 0;
	if(XR_FAILED(xrLocateViews(g.session, &info, &state, 2, &count, fresh)) ||
	   count != 2 ||
	   (state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) == 0)
		return false;

	float origPos[2][3], origQuat[2][4], newPos[2][3], newQuat[2][4];
	for(int eye = 0; eye < 2; ++eye){
		origPos[eye][0]  = g.frameInitialViews[eye].pose.position.x;
		origPos[eye][1]  = g.frameInitialViews[eye].pose.position.y;
		origPos[eye][2]  = g.frameInitialViews[eye].pose.position.z;
		origQuat[eye][0] = g.frameInitialViews[eye].pose.orientation.x;
		origQuat[eye][1] = g.frameInitialViews[eye].pose.orientation.y;
		origQuat[eye][2] = g.frameInitialViews[eye].pose.orientation.z;
		origQuat[eye][3] = g.frameInitialViews[eye].pose.orientation.w;
		newPos[eye][0]   = fresh[eye].pose.position.x;
		newPos[eye][1]   = fresh[eye].pose.position.y;
		newPos[eye][2]   = fresh[eye].pose.position.z;
		newQuat[eye][0]  = fresh[eye].pose.orientation.x;
		newQuat[eye][1]  = fresh[eye].pose.orientation.y;
		newQuat[eye][2]  = fresh[eye].pose.orientation.z;
		newQuat[eye][3]  = fresh[eye].pose.orientation.w;
	}
	if(!VrLateLatch::ValidateStereoDelta(origPos, origQuat, newPos, newQuat))
		return false;

	g.frameLatchedViews[0] = fresh[0];
	g.frameLatchedViews[1] = fresh[1];
	g.framePoseLatched = true;
#ifndef MIAMIVR_BRINGUP
	{
		const float q[4] = {
			fresh[0].pose.orientation.x, fresh[0].pose.orientation.y,
			fresh[0].pose.orientation.z, fresh[0].pose.orientation.w
		};
		QuestAudio::PublishRtHeadOrientation(q, (long long)g.predictedDisplayTime);
	}
#endif

	for(int eye = 0; eye < 2; ++eye){
		const Mat4 proj = projectionFromFov(
			fresh[eye].fov, XrMath::kProjectionNearZ, XrMath::kProjectionFarZ);
		const Mat4 view = viewFromPose(fresh[eye].pose);
		const Mat4 vp = multiply(proj, view);
		memcpy(outViewProj[eye], vp.m, sizeof(float) * 16);
	}

	XrPosef head = fresh[0].pose;
	head.position.x = (fresh[0].pose.position.x + fresh[1].pose.position.x) * 0.5f;
	head.position.y = (fresh[0].pose.position.y + fresh[1].pose.position.y) * 0.5f;
	head.position.z = (fresh[0].pose.position.z + fresh[1].pose.position.z) * 0.5f;
	if(outHeadPos){
		outHeadPos[0] = head.position.x;
		outHeadPos[1] = head.position.y;
		outHeadPos[2] = head.position.z;
	}
	if(outIm2dWorld){
		const uint32_t frameW = (g.drsEnabled && !g.fragmentDensityMapEnabled &&
		                         g.activeRenderWidth > 0 && g.activeRenderWidth <= g.renderWidth)
			? g.activeRenderWidth : g.renderWidth;
		const uint32_t frameH = (g.drsEnabled && !g.fragmentDensityMapEnabled &&
		                         g.activeRenderHeight > 0 && g.activeRenderHeight <= g.renderHeight)
			? g.activeRenderHeight : g.renderHeight;
		const Mat4 im2d = im2dPlane(head, (float)frameW, (float)frameH,
		                            g.frameIm2dDistance,
		                            2.0f * g.frameIm2dDistance * g.frameViewWindowX,
		                            2.0f * g.frameIm2dDistance * g.frameViewWindowY);
		memcpy(outIm2dWorld, im2d.m, sizeof(float) * 16);
	}
	return true;
}

void
setDynamicResolutionEnabled(bool enabled)
{
	if(g.drsEnabled == enabled)
		return;
	g.drsEnabled = enabled;
	if(!enabled){
		VrDynamicResolution::Reset(g.drsState, g.renderWidth, g.renderHeight);
		g.activeRenderWidth = g.renderWidth;
		g.activeRenderHeight = g.renderHeight;
	}
}

bool
getDynamicResolutionEnabled(void)
{
	return g.drsEnabled;
}

float
getDynamicResolutionScale(void)
{
	return g.drsEnabled ? g.drsState.currentScale : 1.0f;
}

void
getActiveRenderExtent(unsigned int *outWidth, unsigned int *outHeight)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive){
		if(outWidth)
			*outWidth = RenderDebug::sessionGraphics.width;
		if(outHeight)
			*outHeight = RenderDebug::sessionGraphics.height;
		return;
	}
#endif
	const bool scaled = g.drsEnabled && !g.fragmentDensityMapEnabled && !g.theaterMode &&
	                    g.activeRenderWidth > 0 && g.activeRenderHeight > 0;
	if(outWidth)
		*outWidth = scaled ? g.activeRenderWidth : g.renderWidth;
	if(outHeight)
		*outHeight = scaled ? g.activeRenderHeight : g.renderHeight;
}

void
feedGpuFrameTimeForDrs(float gpuMs)
{
	if(!g.drsEnabled || g.fragmentDensityMapEnabled || g.renderWidth == 0 || g.renderHeight == 0){
		g.activeRenderWidth = g.renderWidth;
		g.activeRenderHeight = g.renderHeight;
		return;
	}
	const float sampleMs = g.appGpuFrameTimeValid ? g.appGpuFrameTimeMs : gpuMs;
	VrDynamicResolution::Update(g.drsState, true, sampleMs, g.currentRefreshRateHz,
	                            g.renderWidth, g.renderHeight);
	g.activeRenderWidth = g.drsState.activeWidth;
	g.activeRenderHeight = g.drsState.activeHeight;
}

void
setPdaCompositorLayerEnabled(bool enabled)
{
	g.pdaCompositorLayerEnabled = enabled;
	if(!enabled)
		g.pdaVisible = false;
}

bool
getPdaCompositorLayerEnabled(void)
{
	return g.pdaCompositorLayerEnabled;
}

bool
isPdaCompositorLayerSupported(void)
{
	return g.maxLayerCount >= 4 && g.session != XR_NULL_HANDLE &&
	       g.commandPool != VK_NULL_HANDLE && !g.pdaSwapchainFailed;
}

void
clearPdaCompositorQuad(void)
{
	g.pdaVisible = false;
}

void
setPdaCompositorQuad(const unsigned char *rgba, int width, int height,
                     const float playPos[3], const float playQuat[4],
                     float widthMeters, float heightMeters)
{
	if(!g.pdaCompositorLayerEnabled || !isPdaCompositorLayerSupported() ||
	   !rgba || width <= 0 || height <= 0 || !playPos || !playQuat ||
	   widthMeters <= 0.01f || heightMeters <= 0.01f){
		g.pdaVisible = false;
		return;
	}

	// Lazily create a dedicated 800x480 RGBA swapchain + staging buffer on first use.
	if(g.pdaSwapchain == XR_NULL_HANDLE){
		XrSwapchainCreateInfo info = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
		info.usageFlags = XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT |
		                  XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
		info.format = (int64_t)VK_FORMAT_R8G8B8A8_SRGB;
		info.sampleCount = 1;
		info.width = (uint32_t)width;
		info.height = (uint32_t)height;
		info.faceCount = 1;
		info.arraySize = 1;
		info.mipCount = 1;
		XrResult res = xrCreateSwapchain(g.session, &info, &g.pdaSwapchain);
		if(XR_FAILED(res)){
			info.format = (int64_t)VK_FORMAT_R8G8B8A8_UNORM;
			res = xrCreateSwapchain(g.session, &info, &g.pdaSwapchain);
		}
		if(XR_FAILED(res)){
			g.pdaSwapchainFailed = true;
			g.pdaVisible = false;
			LOGW("PDA compositor swapchain creation failed (%d); using in-world quad", (int)res);
			return;
		}
		uint32_t count = 0;
		if(XR_FAILED(xrEnumerateSwapchainImages(g.pdaSwapchain, 0, &count, nullptr)) || count == 0){
			xrDestroySwapchain(g.pdaSwapchain);
			g.pdaSwapchain = XR_NULL_HANDLE;
			g.pdaSwapchainFailed = true;
			return;
		}
		std::vector<XrSwapchainImageVulkan2KHR> imgs(count, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
		if(XR_FAILED(xrEnumerateSwapchainImages(g.pdaSwapchain, count, &count,
		                                        (XrSwapchainImageBaseHeader *)imgs.data()))){
			xrDestroySwapchain(g.pdaSwapchain);
			g.pdaSwapchain = XR_NULL_HANDLE;
			g.pdaSwapchainFailed = true;
			return;
		}
		g.pdaImages.resize(count);
		for(uint32_t i = 0; i < count; ++i)
			g.pdaImages[i] = imgs[i].image;
		g.pdaSwapWidth = width;
		g.pdaSwapHeight = height;

		const VkDeviceSize cap = (VkDeviceSize)width * height * 4;
		if(!createBuffer(cap, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &g.pdaStaging, &g.pdaStagingMemory) ||
		   vkMapMemory(g.device, g.pdaStagingMemory, 0, cap, 0, &g.pdaStagingMapped) != VK_SUCCESS){
			g.pdaSwapchainFailed = true;
			return;
		}
		VkCommandBufferAllocateInfo cmdInfo = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
		cmdInfo.commandPool = g.commandPool;
		cmdInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		cmdInfo.commandBufferCount = 1;
		vkAllocateCommandBuffers(g.device, &cmdInfo, &g.pdaCommand);
		VkFenceCreateInfo fenceInfo = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
		vkCreateFence(g.device, &fenceInfo, nullptr, &g.pdaFence);
		LOGI("PDA compositor quad swapchain created (%dx%d, %u images)", width, height, count);
	}

	if(width != g.pdaSwapWidth || height != g.pdaSwapHeight ||
	   !g.pdaStagingMapped || g.pdaCommand == VK_NULL_HANDLE){
		g.pdaVisible = false;
		return;
	}

	g.pdaPose.position.x = playPos[0];
	g.pdaPose.position.y = playPos[1];
	g.pdaPose.position.z = playPos[2];
	g.pdaPose.orientation.x = playQuat[0];
	g.pdaPose.orientation.y = playQuat[1];
	g.pdaPose.orientation.z = playQuat[2];
	g.pdaPose.orientation.w = playQuat[3];
	g.pdaWidthMeters = widthMeters;
	g.pdaHeightMeters = heightMeters;
	g.pdaVisible = true;

	if(g.pdaSubmissionPending){
		const VkResult st = vkGetFenceStatus(g.device, g.pdaFence);
		if(st == VK_NOT_READY)
			return; // Keep previous crisp image on-screen without stalling
		g.pdaSubmissionPending = false;
	}

	memcpy(g.pdaStagingMapped, rgba, (size_t)width * height * 4);
	uint32_t imageIndex = 0;
	XrSwapchainImageAcquireInfo acqInfo = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
	if(XR_FAILED(xrAcquireSwapchainImage(g.pdaSwapchain, &acqInfo, &imageIndex)))
		return;
	XrSwapchainImageWaitInfo waitInfo = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
	waitInfo.timeout = 0;
	if(XR_FAILED(xrWaitSwapchainImage(g.pdaSwapchain, &waitInfo))){
		XrSwapchainImageReleaseInfo relInfo = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
		xrReleaseSwapchainImage(g.pdaSwapchain, &relInfo);
		return;
	}

	vkResetFences(g.device, 1, &g.pdaFence);
	vkResetCommandBuffer(g.pdaCommand, 0);
	VkCommandBufferBeginInfo beginInfo = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	vkBeginCommandBuffer(g.pdaCommand, &beginInfo);

	VkImage targetImg = g.pdaImages[imageIndex];
	VkImageMemoryBarrier toDst = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toDst.image = targetImg;
	toDst.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	toDst.srcAccessMask = 0;
	toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	vkCmdPipelineBarrier(g.pdaCommand, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
	                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);

	VkBufferImageCopy region = {};
	region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	region.imageExtent = { (uint32_t)width, (uint32_t)height, 1 };
	vkCmdCopyBufferToImage(g.pdaCommand, g.pdaStaging, targetImg,
	                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

	VkImageMemoryBarrier toRead = toDst;
	toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	vkCmdPipelineBarrier(g.pdaCommand, VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toRead);

	vkEndCommandBuffer(g.pdaCommand);
	VkSubmitInfo sub = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
	sub.commandBufferCount = 1;
	sub.pCommandBuffers = &g.pdaCommand;
	if(vkQueueSubmit(g.queue, 1, &sub, g.pdaFence) == VK_SUCCESS)
		g.pdaSubmissionPending = true;

	XrSwapchainImageReleaseInfo relInfo = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
	xrReleaseSwapchainImage(g.pdaSwapchain, &relInfo);
}

void
setCompositorSharpeningMode(int mode)
{
	if(mode < COMPOSITOR_SHARPENING_OFF) mode = COMPOSITOR_SHARPENING_OFF;
	if(mode >= COMPOSITOR_SHARPENING_COUNT) mode = COMPOSITOR_SHARPENING_COUNT - 1;
	g.compositorSharpeningMode = mode;
}

int
getCompositorSharpeningMode(void)
{
	return g.compositorSharpeningMode;
}

bool
isCompositorSharpeningSupported(void)
{
	return g.hasCompositionLayerSettingsExt;
}

void
setCurvedTheaterEnabled(bool enabled)
{
	g.curvedTheaterEnabled = enabled;
}

bool
getCurvedTheaterEnabled(void)
{
	return g.curvedTheaterEnabled;
}

bool
isCurvedTheaterSupported(void)
{
	return g.hasCylinderLayerExt;
}

void
setVisibilityMaskEnabled(bool enabled)
{
	g.visibilityMaskEnabled = enabled;
}

bool
getVisibilityMaskEnabled(void)
{
	return g.visibilityMaskEnabled;
}

bool
isVisibilityMaskSupported(void)
{
	return g.hasVisibilityMaskExt &&
	       (!g.visibilityMaskIndices[0].empty() || !g.visibilityMaskIndices[1].empty());
}

bool
getVisibilityMask(int eye, const float **xyOut, unsigned int *vertexCountOut,
                  const unsigned int **indicesOut, unsigned int *indexCountOut,
                  unsigned int *generationOut)
{
	if(eye < 0 || eye >= 2 || !g.hasVisibilityMaskExt || !g.visibilityMaskEnabled ||
	   g.visibilityMaskVertices[eye].empty() || g.visibilityMaskIndices[eye].empty())
		return false;
	if(xyOut) *xyOut = g.visibilityMaskVertices[eye].data();
	if(vertexCountOut) *vertexCountOut = (unsigned int)(g.visibilityMaskVertices[eye].size() / 2u);
	if(indicesOut) *indicesOut = g.visibilityMaskIndices[eye].data();
	if(indexCountOut) *indexCountOut = (unsigned int)g.visibilityMaskIndices[eye].size();
	if(generationOut) *generationOut = g.visibilityMaskGeneration;
	return true;
}

void
getCurrentEyeFovTangents(float outTanLrtb[2][4])
{
	if(!outTanLrtb)
		return;
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive){
		for(int i = 0; i < 2; ++i){
			outTanLrtb[i][0] = -1.0f;
			outTanLrtb[i][1] = 1.0f;
			outTanLrtb[i][2] = 1.0f;
			outTanLrtb[i][3] = -1.0f;
		}
		return;
	}
#endif
	memcpy(outTanLrtb, g.currentEyeFovTanLrtb, sizeof(g.currentEyeFovTanLrtb));
}

void
setDepthLayerEnabled(bool enabled)
{
	g.depthLayerEnabled = enabled;
}

bool
getDepthLayerEnabled(void)
{
	return g.depthLayerEnabled;
}

bool
isDepthLayerSupported(void)
{
	return g.hasDepthLayerExt && g.depthLayerReady;
}

bool
getCurrentDepthLayerTarget(VkImageView *depthViewOut, unsigned int *widthOut,
                           unsigned int *heightOut, VkFormat *depthFormatOut,
                           VkImage *depthImageOut, bool *supportsTransferDstOut)
{
	if(g.currentDepthLayerView == VK_NULL_HANDLE &&
	   g.currentDepthLayerImage == VK_NULL_HANDLE)
		return false;
	if(depthViewOut) *depthViewOut = g.currentDepthLayerView;
	if(widthOut) *widthOut = g.depthLayerWidth;
	if(heightOut) *heightOut = g.depthLayerHeight;
	if(depthFormatOut) *depthFormatOut = g.depthLayerFormat;
	if(depthImageOut) *depthImageOut = g.currentDepthLayerImage;
	if(supportsTransferDstOut) *supportsTransferDstOut = g.currentDepthLayerTransferDst;
	return true;
}

void
setSpaceWarpEnabled(bool enabled)
{
	if(g.spaceWarpEnabled != enabled){
		g.spaceWarpEnabled = enabled;
		g.spaceWarpHistoryValid = false;
		LOGI("XR_FB_space_warp %s (ready=%d)", enabled ? "enabled" : "disabled", g.spaceWarpReady ? 1 : 0);
	}
}

bool
getSpaceWarpEnabled(void)
{
	return g.spaceWarpEnabled;
}

bool
isSpaceWarpSupported(void)
{
	return g.spaceWarpReady;
}

bool
getCurrentSpaceWarpTargets(VkImageView *motionViewOut, VkImageView *depthViewOut,
                           uint32_t *widthOut, uint32_t *heightOut,
                           VkFormat *depthFormatOut)
{
	if(g.currentSpaceWarpMotionView == VK_NULL_HANDLE ||
	   g.currentSpaceWarpDepthView == VK_NULL_HANDLE)
		return false;
	if(motionViewOut) *motionViewOut = g.currentSpaceWarpMotionView;
	if(depthViewOut) *depthViewOut = g.currentSpaceWarpDepthView;
	if(widthOut) *widthOut = g.spaceWarpWidth;
	if(heightOut) *heightOut = g.spaceWarpHeight;
	if(depthFormatOut) *depthFormatOut = g.spaceWarpDepthFormat;
	return true;
}

void
notifySpaceWarpRecorded(bool recorded, bool historyValid,
                        const float appDeltaPos[3], const float appDeltaQuat[4])
{
	g.spaceWarpRecordedByRenderer = recorded;
	g.spaceWarpHistoryValidByRenderer = historyValid;
	if(historyValid && appDeltaPos && appDeltaQuat){
		g.spaceWarpAppDeltaPose.position = { appDeltaPos[0], appDeltaPos[1], appDeltaPos[2] };
		g.spaceWarpAppDeltaPose.orientation = { appDeltaQuat[0], appDeltaQuat[1], appDeltaQuat[2], appDeltaQuat[3] };
	}else{
		g.spaceWarpAppDeltaPose = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
	}
}

void
notifyDepthLayerRecorded(bool recorded)
{
	g.depthLayerRecordedByRenderer = recorded;
}

void
triggerHaptic(int hand, float amplitude, float frequencyHz, float durationMs)
{
	triggerLocalizedHaptic(hand, HAPTIC_LOCATION_MAIN, amplitude, frequencyHz, durationMs);
}

bool
isLocalizedHapticSupported(void)
{
	if(!g.hasFbTouchProExt)
		return false;
	if(g.hapticTriggerAction == XR_NULL_HANDLE && g.hapticThumbAction == XR_NULL_HANDLE)
		return false;
	return strstr(g.activeInteractionProfilePath, "touch_controller_pro") != nullptr;
}

void
triggerLocalizedHaptic(int hand, int location, float amplitude,
                       float frequencyHz, float durationMs)
{
	if(hand < 0 || hand > 1 || g.session == XR_NULL_HANDLE ||
	   g.sessionState != XR_SESSION_STATE_FOCUSED)
		return;
	XrAction targetAction = g.hapticAction;
	if(location != HAPTIC_LOCATION_MAIN){
		// Only route to localized trigger/thumb actuators when Touch Pro is the
		// active interaction profile; otherwise avoid stomping the main grip motor
		// (which callers already drive via triggerHaptic / triggerHapticPcm).
		if(!isLocalizedHapticSupported())
			return;
		if(location == HAPTIC_LOCATION_TRIGGER && g.hapticTriggerAction != XR_NULL_HANDLE)
			targetAction = g.hapticTriggerAction;
		else if(location == HAPTIC_LOCATION_THUMB && g.hapticThumbAction != XR_NULL_HANDLE)
			targetAction = g.hapticThumbAction;
		else
			return;
	}
	if(targetAction == XR_NULL_HANDLE)
		return;
	XrHapticVibration vibration = { XR_TYPE_HAPTIC_VIBRATION };
	vibration.amplitude = amplitude < 0.f ? 0.f : amplitude > 1.f ? 1.f : amplitude;
	vibration.frequency = frequencyHz;
	vibration.duration = (XrDuration)(durationMs * 1000000.0f);
	XrHapticActionInfo info = { XR_TYPE_HAPTIC_ACTION_INFO };
	info.action = targetAction;
	info.subactionPath = g.handPath[hand];
	XrResult res = xrApplyHapticFeedback(g.session, &info,
	                                     (const XrHapticBaseHeader *)&vibration);
	// Fall back to main grip motor if a localized Touch Pro actuator fails.
	if(XR_FAILED(res) && targetAction != g.hapticAction && g.hapticAction != XR_NULL_HANDLE){
		info.action = g.hapticAction;
		xrApplyHapticFeedback(g.session, &info,
		                      (const XrHapticBaseHeader *)&vibration);
	}
}

bool
isHapticPcmSupported(void)
{
	return g.hasHapticPcmExt;
}

void
triggerHapticPcm(int hand, const float *samples, unsigned int sampleCount,
                 float sampleRate, bool append)
{
	if(hand < 0 || hand > 1 || !samples || sampleCount == 0 ||
	   g.session == XR_NULL_HANDLE || g.hapticAction == XR_NULL_HANDLE ||
	   g.sessionState != XR_SESSION_STATE_FOCUSED)
		return;
	if(g.hasHapticPcmExt){
		XrHapticActionInfo info = { XR_TYPE_HAPTIC_ACTION_INFO };
		info.action = g.hapticAction;
		info.subactionPath = g.handPath[hand];
		float effectiveRate = sampleRate;
		if(effectiveRate <= 0.0f && g.getDeviceSampleRate != nullptr){
			XrDevicePcmSampleRateGetInfoFB rateInfo = { XR_TYPE_DEVICE_PCM_SAMPLE_RATE_GET_INFO_FB };
			if(XR_SUCCEEDED(g.getDeviceSampleRate(g.session, &info, &rateInfo)) &&
			   rateInfo.sampleRate > 0.0f)
				effectiveRate = rateInfo.sampleRate;
		}
		if(effectiveRate <= 0.0f)
			effectiveRate = 4000.0f;
		// Back the PCM payload with a static zero-padded buffer of full
		// XR_MAX_HAPTIC_PCM_BUFFER_SIZE_FB capacity so even a misbehaving runtime
		// cannot read past the caller's stack array.
		static float sPcmStaging[XR_MAX_HAPTIC_PCM_BUFFER_SIZE_FB] = {};
		static uint32_t sPrevWritten = 0;
		const uint32_t clampedCount = sampleCount > XR_MAX_HAPTIC_PCM_BUFFER_SIZE_FB ?
			XR_MAX_HAPTIC_PCM_BUFFER_SIZE_FB : sampleCount;
		memcpy(sPcmStaging, samples, clampedCount * sizeof(float));
		if(clampedCount < sPrevWritten)
			memset(sPcmStaging + clampedCount, 0, (sPrevWritten - clampedCount) * sizeof(float));
		sPrevWritten = clampedCount;
		uint32_t consumed = 0;
		XrHapticPcmVibrationFB pcm = { XR_TYPE_HAPTIC_PCM_VIBRATION_FB };
		pcm.bufferSize = clampedCount;
		pcm.buffer = sPcmStaging;
		pcm.sampleRate = effectiveRate;
		pcm.append = append ? XR_TRUE : XR_FALSE;
		pcm.samplesConsumed = &consumed;
		const XrResult res = xrApplyHapticFeedback(g.session, &info,
		                                           (const XrHapticBaseHeader *)&pcm);
		if(XR_SUCCEEDED(res))
			return;
		if(res == XR_ERROR_FUNCTION_UNSUPPORTED || res == XR_ERROR_FEATURE_UNSUPPORTED ||
		   res == XR_ERROR_RUNTIME_FAILURE){
			LOGW("xrApplyHapticFeedback(PCM) failed (%d); falling back to standard vibration haptics",
			     (int)res);
			g.hasHapticPcmExt = false;
			g.getDeviceSampleRate = nullptr;
		}
	}
	// Graceful fallback: peak amplitude & approximate duration on standard vibration.
	float peak = 0.0f;
	for(unsigned int i = 0; i < sampleCount; ++i){
		const float a = fabsf(samples[i]);
		if(a > peak) peak = a;
	}
	const float rate = sampleRate > 0.0f ? sampleRate : 4000.0f;
	const float durationMs = (float)sampleCount / rate * 1000.0f;
	triggerHaptic(hand, peak, 160.0f, durationMs < 10.0f ? 10.0f : durationMs);
}

bool
pollEvents(void)
{
	XrEventDataBuffer event;
	for(;;){
		event = { XR_TYPE_EVENT_DATA_BUFFER };
		const XrResult pollRes = xrPollEvent(g.instance, &event);
		if(pollRes == XR_EVENT_UNAVAILABLE)
			break;
		if(pollRes != XR_SUCCESS){
			if(pollRes == XR_ERROR_INSTANCE_LOST ||
			   pollRes == XR_ERROR_SESSION_LOST ||
			   pollRes == XR_ERROR_HANDLE_INVALID){
				LOGE("xrPollEvent fatal OpenXR loss (%d); stopping session for clean shutdown",
				     (int)pollRes);
				g.running = false;
				g.exitRequested = true;
			}
			break;
		}

		switch(event.type){
		case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
			const XrEventDataSessionStateChanged &changed =
				*(const XrEventDataSessionStateChanged *)&event;
			g.sessionState = changed.state;
			// Regaining focus alone must not resurrect the last focused sample.
			// Wait for a new successful sync, including STOPPING/READY restarts.
			clearInput();
			LOGI("session state -> %d", (int)g.sessionState);

			if(g.sessionState == XR_SESSION_STATE_READY){
				XrSessionBeginInfo beginInfo = { XR_TYPE_SESSION_BEGIN_INFO };
				beginInfo.primaryViewConfigurationType =
					XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
				if(XR_SUCCEEDED(xrBeginSession(g.session, &beginInfo))){
					g.running = true;
					applyAndroidThreadSettings("session READY");
					g.refreshRateRequestAttempted = false;
					g.refreshRateRetryCount = 0;
					g.nextRefreshRateRetryTime = 0;
					applyPerformanceMode(true);
					applyGpuPerformanceMode(true);
				}
			}else if(g.sessionState == XR_SESSION_STATE_FOCUSED){
				applyAndroidThreadSettings("session FOCUSED");
				refreshActiveInteractionProfile();
				// Some runtimes re-evaluate clock policy as focus changes, so
				// reassert explicit hints after the session gains focus.
				applyPerformanceMode(true);
				applyGpuPerformanceMode(true);
				// Apply the target refresh rate after the session owns focus.
				if(!g.refreshRateRequestAttempted){
					g.refreshRateRequestAttempted = true;
					requestPreferredDisplayRefreshRate();
					g.refreshRateRetryCount = 1;
				}
			}else if(g.sessionState == XR_SESSION_STATE_STOPPING){
				g.running = false;
				xrEndSession(g.session);
			}else if(g.sessionState == XR_SESSION_STATE_EXITING ||
			         g.sessionState == XR_SESSION_STATE_LOSS_PENDING){
				g.running = false;
				g.exitRequested = true;
			}
			break;
		}
		case XR_TYPE_EVENT_DATA_PERF_SETTINGS_EXT: {
			const XrEventDataPerfSettingsEXT &changed =
				*(const XrEventDataPerfSettingsEXT *)&event;
			if(changed.toLevel == XR_PERF_SETTINGS_NOTIF_LEVEL_NORMAL_EXT)
				LOGI("OpenXR performance notification: %s/%s %d -> %d",
				     performanceDomainName(changed.domain),
				     performanceSubDomainName(changed.subDomain),
				     (int)changed.fromLevel, (int)changed.toLevel);
			else
				LOGW("OpenXR performance warning: %s/%s %d -> %d",
				     performanceDomainName(changed.domain),
				     performanceSubDomainName(changed.subDomain),
				     (int)changed.fromLevel, (int)changed.toLevel);
			if(changed.subDomain == XR_PERF_SETTINGS_SUB_DOMAIN_THERMAL_EXT &&
			   changed.toLevel != XR_PERF_SETTINGS_NOTIF_LEVEL_NORMAL_EXT){
				g.boostThermallyBlocked = true;
				if(g.cpuBoostActive ||
				   g.requestedPerformanceMode == PERFORMANCE_MODE_BOOST)
					finishPerformanceBoost("thermal warning", true);
				else
					LOGW("OpenXR CPU Boost blocked until a new session due to thermal warning");
			}
			break;
		}
		case XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT: {
			const XrEventDataUserPresenceChangedEXT &presence =
				*(const XrEventDataUserPresenceChangedEXT *)&event;
			g.userPresent = (presence.isUserPresent == XR_TRUE);
			LOGI("OpenXR user presence changed: %s", g.userPresent ? "PRESENT" : "AWAY");
			if(!g.userPresent)
				clearInput();
			break;
		}
		case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
			g.exitRequested = true;
			break;
		case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
			refreshActiveInteractionProfile();
			break;
		case XR_TYPE_EVENT_DATA_VISIBILITY_MASK_CHANGED_KHR: {
			const XrEventDataVisibilityMaskChangedKHR &changed =
				*(const XrEventDataVisibilityMaskChangedKHR *)&event;
			if(changed.viewConfigurationType == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
				refreshVisibilityMask(changed.viewIndex);
			break;
		}
		case XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB: {
			const XrEventDataDisplayRefreshRateChangedFB &changed =
				*(const XrEventDataDisplayRefreshRateChangedFB *)&event;
			g.currentRefreshRateHz = changed.toDisplayRefreshRate;
			LOGI("display refresh changed: %.1f -> %.1f Hz",
			     changed.fromDisplayRefreshRate,
			     changed.toDisplayRefreshRate);
			if(fabsf(changed.toDisplayRefreshRate -
			         g.targetRefreshRateHz) < 0.5f){
				g.refreshRateRetryCount = 8;
			}else{
				g.refreshRateRetryCount = 0;
				g.nextRefreshRateRetryTime = 0;
			}
			break;
		}
		default:
			break;
		}
	}
	return !g.exitRequested;
}

bool
shouldRender(void)
{
#ifdef LIBERTYVR_DESKTOP
	if(RenderDebug::sessionActive)
		return true;
#endif
	// Keep pumping xrWaitFrame/xrBeginFrame/xrEndFrame while a requested panel
	// refresh change is pending.  Quest does not advance the session to
	// FOCUSED or deliver the changed event until frames are pumped.
	return g.running;
}

bool
hasTrackedGameplayHeadPose(void)
{
	return g.headPoseTrackedForFrame && !g.theaterMode;
}

void
renderFrame(void)
{
	// Also invalidate samples if waiting/beginning this frame fails.
	clearInput();
	g.headPoseTrackedForFrame = false;
	g.inImmersiveFrame = false;
	g.replayForwardViewActive = false;
	if(!g.running)
		return;

	XrFrameWaitInfo waitInfo = { XR_TYPE_FRAME_WAIT_INFO };
	XrFrameState frameState = { XR_TYPE_FRAME_STATE };
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	const int64_t pacingStart = monotonicTimeNs();
#endif
	const XrResult waitRes = xrWaitFrame(g.session, &waitInfo, &frameState);
	if(XR_FAILED(waitRes)){
		if(waitRes == XR_ERROR_SESSION_LOST ||
		   waitRes == XR_ERROR_INSTANCE_LOST ||
		   waitRes == XR_ERROR_HANDLE_INVALID){
			LOGE("xrWaitFrame fatal OpenXR loss (%d); stopping session for clean shutdown",
			     (int)waitRes);
			g.running = false;
			g.exitRequested = true;
		}
		return;
	}
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	const int64_t pacingWaitEnd = monotonicTimeNs();
#endif
	g.predictedDisplayTime = frameState.predictedDisplayTime;
	g.lastPredictedDisplayTimeNs = (long long)frameState.predictedDisplayTime;
	if(g.cpuBoostActive){
		if(g.boostExpiryDisplayTime == 0)
			g.boostExpiryDisplayTime = frameState.predictedDisplayTime +
				kPerformanceBoostDurationNs;
		const bool displayExpired =
			frameState.predictedDisplayTime >= g.boostExpiryDisplayTime;
		const bool monotonicExpired = g.boostExpiryMonotonicNs > 0 &&
			monotonicTimeNs() >= g.boostExpiryMonotonicNs;
		if(displayExpired || monotonicExpired)
			finishPerformanceBoost("25 second timeout", false);
	}

	// A focused Quest session can acknowledge a rate request before the display
	// has actually switched. Retry at a low rate for a bounded period, stopping
	// as soon as the runtime confirms the stable 72 Hz target.
	if(g.sessionState == XR_SESSION_STATE_FOCUSED && g.hasRefreshRateExt &&
	   g.getRefreshRate != nullptr && g.refreshRateRetryCount < 8 &&
	   (g.nextRefreshRateRetryTime == 0 ||
	    frameState.predictedDisplayTime >= g.nextRefreshRateRetryTime)){
		float current = 0.0f;
		const XrResult currentResult =
			g.getRefreshRate(g.session, &current);
		if(XR_SUCCEEDED(currentResult) &&
		   fabsf(current - g.targetRefreshRateHz) < 0.5f){
			g.currentRefreshRateHz = current;
			LOGI("display refresh confirmed at %.1f Hz", current);
			g.refreshRateRetryCount = 8;
		}else{
			requestPreferredDisplayRefreshRate();
			g.refreshRateRetryCount++;
			g.nextRefreshRateRetryTime =
				frameState.predictedDisplayTime + (XrTime)1000000000;
		}
	}

	XrFrameBeginInfo beginInfo = { XR_TYPE_FRAME_BEGIN_INFO };
	const XrResult beginRes = xrBeginFrame(g.session, &beginInfo);
	if(XR_FAILED(beginRes)){
		if(beginRes == XR_ERROR_SESSION_LOST ||
		   beginRes == XR_ERROR_INSTANCE_LOST ||
		   beginRes == XR_ERROR_HANDLE_INVALID){
			LOGE("xrBeginFrame fatal OpenXR loss (%d); stopping session for clean shutdown",
			     (int)beginRes);
			g.running = false;
			g.exitRequested = true;
		}
		return;
	}
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	const int64_t pacingBeginEnd = monotonicTimeNs();
#endif

	// Sampled once per frame, after the wait, so the state the game reads is
	// the freshest available for this display time.
	syncInput();

	XrCompositionLayerProjectionView projectionViews[2] = {};
	XrCompositionLayerSpaceWarpInfoFB spaceWarpInfo[2] = {};
	XrCompositionLayerDepthInfoKHR depthLayerInfo[2] = {};
	XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
	XrCompositionLayerQuad theaterLayer = { XR_TYPE_COMPOSITION_LAYER_QUAD };
	XrCompositionLayerCylinderKHR theaterCylinderLayer = { XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR };
	XrCompositionLayerQuad debugLayer = { XR_TYPE_COMPOSITION_LAYER_QUAD };
	XrCompositionLayerQuad recordingLayer = { XR_TYPE_COMPOSITION_LAYER_QUAD };
	XrCompositionLayerQuad pdaLayer = { XR_TYPE_COMPOSITION_LAYER_QUAD };
	XrCompositionLayerSettingsFB sceneSettings = { XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB };
	XrCompositionLayerSettingsFB uiSettings = { XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB };
	const bool applyLayerSettings =
		g.hasCompositionLayerSettingsExt &&
		g.compositorSharpeningMode != COMPOSITOR_SHARPENING_OFF;
	if(applyLayerSettings){
		sceneSettings.layerFlags =
			(g.compositorSharpeningMode == COMPOSITOR_SHARPENING_QUALITY)
				? (XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB |
				   XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB)
				: (XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB |
				   XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB);
		uiSettings.layerFlags =
			XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB |
			XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB;
	}
	constexpr uint32_t kMaxLocalLayers = 8;
	const uint32_t allowedLayers = g.maxLayerCount > 0
		? (g.maxLayerCount < kMaxLocalLayers ? g.maxLayerCount : kMaxLocalLayers)
		: 3u;
	const XrCompositionLayerBaseHeader *layers[kMaxLocalLayers] = {};
	uint32_t layerCount = 0;

	if(frameState.shouldRender){
#ifndef MIAMIVR_BRINGUP
		androidgame::SimulationReplayBeginCaptureFrame(g.vkInstance);
#endif
		XrViewState viewState = { XR_TYPE_VIEW_STATE };
		XrViewLocateInfo locateInfo = { XR_TYPE_VIEW_LOCATE_INFO };
		locateInfo.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
		locateInfo.displayTime = frameState.predictedDisplayTime;
		locateInfo.space = g.space;

		XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
		uint32_t viewCount = 0;
		XrResult located = xrLocateViews(g.session, &locateInfo, &viewState,
		                                 2, &viewCount, views);

		// Fall back to LOCAL when the chosen space is not reporting an
		// orientation. STAGE stops doing so without a configured play area,
		// and refusing to render then is what left the compositor with nothing
		// to show but its placeholder panel.
		XrSpace submitSpace = g.space;
		if((XR_FAILED(located) ||
		    (viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) == 0) &&
		   g.localSpace != XR_NULL_HANDLE){
			locateInfo.space = g.localSpace;
			located = xrLocateViews(g.session, &locateInfo, &viewState,
			                        2, &viewCount, views);
			submitSpace = g.localSpace;
		}

		// Only orientation is required. A missing position means the runtime
		// could not place the head in the world, which is worth rendering
		// through with a stale position rather than dropping the frame.
		static XrViewStateFlags reportedFlags = ~(XrViewStateFlags)0;
		if(viewState.viewStateFlags != reportedFlags){
			reportedFlags = viewState.viewStateFlags;
			LOGI("view state flags 0x%llx", (unsigned long long)reportedFlags);
		}

		const XrViewStateFlags trackedHeadFlags =
			XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT |
			XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
		g.headPoseTrackedForFrame = XR_SUCCEEDED(located) && viewCount == 2 &&
			g.sessionState == XR_SESSION_STATE_FOCUSED &&
			(viewState.viewStateFlags & trackedHeadFlags) == trackedHeadFlags;
		if(XR_SUCCEEDED(located) && viewCount == 2 &&
		   (viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0){
#ifndef MIAMIVR_BRINGUP
			const float rtHeadQ[4] = {
				views[0].pose.orientation.x, views[0].pose.orientation.y,
				views[0].pose.orientation.z, views[0].pose.orientation.w
			};
			QuestAudio::PublishRtHeadOrientation(rtHeadQ, (long long)frameState.predictedDisplayTime);
#endif
		}
		if(XR_SUCCEEDED(located) && viewCount == 2 &&
		   (viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0 &&
		   (locateControllerPoses(submitSpace,
		                          frameState.predictedDisplayTime), true) &&
		   renderLayer(views, submitSpace)){

			if(g.theaterMode){
				// Anchor the theater quad in LOCAL space (eye-level origin) when
				// available, because some runtimes place STAGE floor origin well
				// below headset eye height on initial startup.
				XrSpace theaterBaseSpace = submitSpace;
				XrView theaterViews[2] = { views[0], views[1] };
				XrViewStateFlags theaterViewFlags = viewState.viewStateFlags;
				if(g.localSpace != XR_NULL_HANDLE && submitSpace != g.localSpace){
					XrViewState localState = { XR_TYPE_VIEW_STATE };
					XrViewLocateInfo localLocate = locateInfo;
					localLocate.space = g.localSpace;
					XrView localViews[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
					uint32_t localViewCount = 0;
					const XrResult localRes = xrLocateViews(
						g.session, &localLocate, &localState,
						2, &localViewCount, localViews);
					if(XR_SUCCEEDED(localRes) && localViewCount == 2 &&
					   (localState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0){
						theaterBaseSpace = g.localSpace;
						theaterViews[0] = localViews[0];
						theaterViews[1] = localViews[1];
						theaterViewFlags = localState.viewStateFlags;
					}
				}
				const bool wasValid = g.theaterAnchor.valid;
				// Latch yaw/eye height only after tracking and focus are ready.
				// Until then, show an eye-level VIEW-space screen rather than
				// freezing the startup runtime's provisional pose.
				g.theaterAnchor.update(theaterBaseSpace, theaterViews, theaterViewFlags,
					g.sessionState == XR_SESSION_STATE_FOCUSED);
				if(!wasValid && g.theaterAnchor.valid){
					const XrPosef p = g.theaterAnchor.layerPose();
					LOGI("Theater anchor latched in %s space at pos=(%.2f, %.2f, %.2f)",
					     theaterBaseSpace == g.localSpace ? "LOCAL" :
					     XrPolicy::referenceSpaceName(g.primarySpaceType),
					     p.position.x, p.position.y, p.position.z);
				}
				const XrSpace theaterSpace = g.theaterAnchor.layerSpace(g.viewSpace);
				if(g.hasCylinderLayerExt && g.curvedTheaterEnabled){
					constexpr float kTheaterArcWidth = 2.56f;
					constexpr float kTheaterHeight = 1.44f;
					constexpr float kTheaterRadius = 3.0f;
					theaterCylinderLayer.space = theaterSpace;
					theaterCylinderLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
					theaterCylinderLayer.subImage.swapchain = g.swapchain;
					theaterCylinderLayer.subImage.imageRect.extent = {
						(int32_t)g.renderWidth, (int32_t)g.renderHeight };
					theaterCylinderLayer.subImage.imageArrayIndex = 0;
					theaterCylinderLayer.pose = g.theaterAnchor.cylinderPose(kTheaterRadius);
					theaterCylinderLayer.radius = kTheaterRadius;
					theaterCylinderLayer.centralAngle =
						XrMath::TheaterAnchor::cylinderCentralAngle(kTheaterRadius, kTheaterArcWidth);
					theaterCylinderLayer.aspectRatio =
						XrMath::TheaterAnchor::cylinderAspectRatio(kTheaterArcWidth, kTheaterHeight);
					if(applyLayerSettings)
						theaterCylinderLayer.next = &sceneSettings;
					layers[0] = (const XrCompositionLayerBaseHeader *)&theaterCylinderLayer;
					layerCount = theaterCylinderLayer.space != XR_NULL_HANDLE ? 1 : 0;
				}else{
					theaterLayer.space = theaterSpace;
					theaterLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
					theaterLayer.subImage.swapchain = g.swapchain;
					theaterLayer.subImage.imageRect.extent = {
						(int32_t)g.renderWidth, (int32_t)g.renderHeight };
					theaterLayer.subImage.imageArrayIndex = 0;
					theaterLayer.pose = g.theaterAnchor.layerPose();
					// Keep the complete 16:9 frame comfortably inside the Quest
					// binocular field of view. The old 3.2 m quad filled roughly
					// 77 degrees horizontally at this two-metre distance.
					theaterLayer.size.width = 2.56f;
					theaterLayer.size.height = 1.44f;
					if(applyLayerSettings)
						theaterLayer.next = &sceneSettings;
					layers[0] =
						(const XrCompositionLayerBaseHeader *)&theaterLayer;
					layerCount = theaterLayer.space != XR_NULL_HANDLE ? 1 : 0;
				}
			}else{
				const bool submitSpaceWarp = g.spaceWarpFrameSubmitted && g.spaceWarpReady;
				const bool submitDepthLayer =
					!submitSpaceWarp && g.depthLayerFrameSubmitted &&
					g.hasDepthLayerExt && g.depthLayerReady;
				const XrSwapchain depthLayerSw =
					(g.depthLayerSwapchain != XR_NULL_HANDLE) ?
						g.depthLayerSwapchain : g.spaceWarpDepthSwapchain;
				const XrView *submitViews = g.framePoseLatched ? g.frameLatchedViews : views;
				const uint32_t subW = (g.drsEnabled && !g.fragmentDensityMapEnabled &&
				                       g.activeRenderWidth > 0 && g.activeRenderWidth <= g.renderWidth)
					? g.activeRenderWidth : g.renderWidth;
				const uint32_t subH = (g.drsEnabled && !g.fragmentDensityMapEnabled &&
				                       g.activeRenderHeight > 0 && g.activeRenderHeight <= g.renderHeight)
					? g.activeRenderHeight : g.renderHeight;
				for(int eye = 0; eye < 2; eye++){
					projectionViews[eye] = {
						XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW };
					projectionViews[eye].pose = submitViews[eye].pose;
					projectionViews[eye].fov = submitViews[eye].fov;
					projectionViews[eye].subImage.swapchain = g.swapchain;
					projectionViews[eye].subImage.imageRect.extent = {
						(int32_t)subW,
						(int32_t)subH };
					// Both eyes share one swapchain; the array index is what
					// separates them, matching the multiview layer.
					projectionViews[eye].subImage.imageArrayIndex =
						(uint32_t)eye;
					if(submitSpaceWarp){
						constexpr float kCompositorDepthFarZ = 10000.0f;
						const bool historyOk =
							g.spaceWarpHistoryValid && g.spaceWarpHistoryValidByRenderer;
						spaceWarpInfo[eye] = {
							XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB };
						spaceWarpInfo[eye].layerFlags = historyOk ? 0 :
							XR_COMPOSITION_LAYER_SPACE_WARP_INFO_FRAME_SKIP_BIT_FB;
						spaceWarpInfo[eye].motionVectorSubImage.swapchain =
							g.spaceWarpMotionSwapchain;
						spaceWarpInfo[eye].motionVectorSubImage.imageRect.extent = {
							(int32_t)g.spaceWarpWidth, (int32_t)g.spaceWarpHeight };
						spaceWarpInfo[eye].motionVectorSubImage.imageArrayIndex =
							(uint32_t)eye;
						spaceWarpInfo[eye].appSpaceDeltaPose = historyOk ?
							g.spaceWarpAppDeltaPose :
							XrPosef{ { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f } };
						spaceWarpInfo[eye].depthSubImage.swapchain =
							g.spaceWarpDepthSwapchain;
						spaceWarpInfo[eye].depthSubImage.imageRect.extent = {
							(int32_t)g.spaceWarpWidth, (int32_t)g.spaceWarpHeight };
						spaceWarpInfo[eye].depthSubImage.imageArrayIndex =
							(uint32_t)eye;
						spaceWarpInfo[eye].minDepth = 0.0f;
						spaceWarpInfo[eye].maxDepth = 1.0f;
						spaceWarpInfo[eye].nearZ = XrMath::kProjectionNearZ;
						spaceWarpInfo[eye].farZ = kCompositorDepthFarZ;
						projectionViews[eye].next = &spaceWarpInfo[eye];
					}else if(submitDepthLayer && depthLayerSw != XR_NULL_HANDLE){
						constexpr float kCompositorDepthFarZ = 10000.0f;
						depthLayerInfo[eye] = {
							XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR };
						depthLayerInfo[eye].subImage.swapchain = depthLayerSw;
						depthLayerInfo[eye].subImage.imageRect.extent = {
							(int32_t)g.depthLayerWidth, (int32_t)g.depthLayerHeight };
						depthLayerInfo[eye].subImage.imageArrayIndex = (uint32_t)eye;
						depthLayerInfo[eye].minDepth = 0.0f;
						depthLayerInfo[eye].maxDepth = 1.0f;
						depthLayerInfo[eye].nearZ = XrMath::kProjectionNearZ;
						depthLayerInfo[eye].farZ = kCompositorDepthFarZ;
						projectionViews[eye].next = &depthLayerInfo[eye];
					}
				}
				g.spaceWarpHistoryValid = submitSpaceWarp;

				const bool pdaUnderlay =
					g.pdaCompositorLayerEnabled && g.pdaVisible &&
					g.pdaSwapchain != XR_NULL_HANDLE &&
					(layerCount + 2) <= allowedLayers;

				layer.space = submitSpace;
				layer.viewCount = 2;
				layer.views = projectionViews;
				if(pdaUnderlay)
					layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
				if(applyLayerSettings)
					layer.next = &sceneSettings;

				if(pdaUnderlay){
					// Submit LovePad 2001 as an opaque crisp OpenXR underlay behind the
					// 3D projection layer. The 3D scene punches an alpha=0 depth-tested
					// window at the PDA glass plane so closer 3D hands, pointing fingers,
					// laser rays, and world objects cleanly occlude the crisp screen.
					pdaLayer.layerFlags = 0;
					pdaLayer.space = submitSpace;
					pdaLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
					pdaLayer.subImage.swapchain = g.pdaSwapchain;
					pdaLayer.subImage.imageRect.extent = {
						(int32_t)g.pdaSwapWidth, (int32_t)g.pdaSwapHeight };
					pdaLayer.pose = g.pdaPose;
					pdaLayer.size.width = g.pdaWidthMeters;
					pdaLayer.size.height = g.pdaHeightMeters;
					if(applyLayerSettings)
						pdaLayer.next = &uiSettings;
					layers[layerCount++] =
						(const XrCompositionLayerBaseHeader *)&pdaLayer;
				}
				layers[layerCount++] =
					(const XrCompositionLayerBaseHeader *)&layer;
			}

			// Head-locked debug overlay: pose and size are the desktop's.
			if(g.debugVisible && g.debugContentWidth > 0 && g.debugSwapchain != XR_NULL_HANDLE &&
			   g.viewSpace != XR_NULL_HANDLE){
				const bool fullMenu = g.debugContentWidth > 512;
				debugLayer.layerFlags =
					XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
				debugLayer.space = g.viewSpace;
				debugLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
				debugLayer.subImage.swapchain = g.debugSwapchain;
				debugLayer.subImage.imageRect.extent = {
					(int32_t)g.debugContentWidth,
					(int32_t)g.debugContentHeight };
				debugLayer.pose.orientation.w = 1.0f;
				debugLayer.pose.position.y = fullMenu ? 0.0f : -0.24f;
				debugLayer.pose.position.z = fullMenu ? -1.65f : -1.5f;
				debugLayer.size.width = fullMenu ? 2.15f : 1.2f;
				debugLayer.size.height =
					debugLayer.size.width*
					(float)g.debugContentHeight/
					(float)g.debugContentWidth;
				bool overlayFits = true;
				if(!fullMenu && g.debugContentHeight == 64){
					// Query in the same head space as this layer, at its display time.
					XrView headViews[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
					XrViewState headState = { XR_TYPE_VIEW_STATE };
					uint32_t headCount = 0;
					locateInfo.space = g.viewSpace;
					overlayFits = XR_SUCCEEDED(xrLocateViews(g.session,
						&locateInfo, &headState, 2, &headCount, headViews)) &&
						headCount == 2 &&
						(headState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) &&
						FitMinimalProfiler(headViews, debugLayer);
				}
				if(overlayFits && layerCount < allowedLayers){
					if(applyLayerSettings)
						debugLayer.next = &uiSettings;
					layers[layerCount++] =
						(const XrCompositionLayerBaseHeader *)&debugLayer;
				}
			}
			if(g.recordingVisible && g.debugSwapchain != XR_NULL_HANDLE && g.viewSpace != XR_NULL_HANDLE &&
			   layerCount < allowedLayers){
				XrView headViews[2] = {{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
				XrViewState headState = {XR_TYPE_VIEW_STATE};
				uint32_t count = 0;
				locateInfo.space = g.viewSpace;
				recordingLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
				recordingLayer.space = g.viewSpace;
				recordingLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
				recordingLayer.subImage.swapchain = g.debugSwapchain;
				recordingLayer.subImage.imageRect.offset.y = kDebugMenuHeight;
				recordingLayer.subImage.imageRect.extent = {kRecordingHudWidth,kRecordingHudHeight};
				const unsigned row = g.debugVisible && g.debugContentWidth == 512 && g.debugContentHeight == 64 ? 1 : 0;
				if(XR_SUCCEEDED(xrLocateViews(g.session,&locateInfo,&headState,2,&count,headViews)) && count == 2 &&
				   (headState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) && FitMinimalProfiler(headViews,recordingLayer,row)){
					if(applyLayerSettings)
						recordingLayer.next = &uiSettings;
					layers[layerCount++] = (const XrCompositionLayerBaseHeader *)&recordingLayer;
				}
			}
		}
	}

	g.headPoseTrackedForFrame = false;
	g.inImmersiveFrame = false;
	// An empty frame is what makes Horizon OS drop the app back to its "still
	// running" panel, so say the first few times it happens and why, instead of
	// letting it pass silently.
	if(layerCount == 0){
		static int reportedEmpty = 0;
		if(reportedEmpty < 5){
			reportedEmpty++;
			LOGE("empty frame submitted (shouldRender=%d): the compositor will "
			     "show the placeholder panel", (int)frameState.shouldRender);
		}
	}

	XrFrameEndInfo endInfo = { XR_TYPE_FRAME_END_INFO };
	endInfo.displayTime = frameState.predictedDisplayTime;
	endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
	endInfo.layerCount = layerCount;
	endInfo.layers = layers;
	XrLocalDimmingFrameEndInfoMETA localDimming = { XR_TYPE_LOCAL_DIMMING_FRAME_END_INFO_META };
	if(g.hasLocalDimmingExt){
		localDimming.localDimmingMode = XR_LOCAL_DIMMING_MODE_ON_META;
		endInfo.next = &localDimming;
	}
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	const int64_t pacingEndStart = monotonicTimeNs();
#endif
	const XrResult ended = xrEndFrame(g.session, &endInfo);
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	// Keep runtime scheduling separate from local game/GPU work and display Hz.
	// Bounded aggregate logging avoids per-frame console I/O in measurements.
	const int64_t pacingEnd = monotonicTimeNs();
	static unsigned pacingFrames = 0;
	static double waitNs = 0, beginNs = 0, workNs = 0, endNs = 0, periodNs = 0;
	waitNs += double(pacingWaitEnd-pacingStart);
	beginNs += double(pacingBeginEnd-pacingWaitEnd);
	workNs += double(pacingEndStart-pacingBeginEnd);
	endNs += double(pacingEnd-pacingEndStart);
	periodNs += double(frameState.predictedDisplayPeriod);
	if(++pacingFrames == 600){
		LOGI("PCVR pacing: wait=%.3f begin=%.3f work=%.3f end=%.3f ms; predicted period=%.3f ms; display=%.1f Hz",
			waitNs/600e6, beginNs/600e6, workNs/600e6, endNs/600e6,
			periodNs/600e6, g.currentRefreshRateHz);
		pacingFrames=0; waitNs=beginNs=workNs=endNs=periodNs=0;
	}
#endif
#ifndef MIAMIVR_BRINGUP
	androidgame::SimulationReplayEndCaptureFrame(XR_SUCCEEDED(ended) && layerCount>0);
#endif
	if(XR_FAILED(ended)){
		static int reportedEnd = 0;
		if(reportedEnd < 5){
			reportedEnd++;
			LOGE("xrEndFrame failed: %d", (int)ended);
		}
		if(ended == XR_ERROR_SESSION_LOST ||
		   ended == XR_ERROR_INSTANCE_LOST ||
		   ended == XR_ERROR_HANDLE_INVALID){
			LOGE("xrEndFrame fatal OpenXR loss (%d); stopping session for clean shutdown",
			     (int)ended);
			g.running = false;
			g.exitRequested = true;
		}
	}

	// Sample after submission so these counters describe the latest app frame.
	// They are consumed by the next frame's debug overlay.
	if(g.performanceMetricsEnabled &&
	   g.queryPerformanceCounter != nullptr){
		auto queryFrameTime = [&](XrPath path, float *value,
		                          bool *valid){
			*valid = false;
			if(path == XR_NULL_PATH)
				return;
			XrPerformanceMetricsCounterMETA counter = {
				XR_TYPE_PERFORMANCE_METRICS_COUNTER_META };
			if(XR_FAILED(g.queryPerformanceCounter(
				g.session, path, &counter)))
				return;
			if(counter.counterUnit !=
			   XR_PERFORMANCE_METRICS_COUNTER_UNIT_MILLISECONDS_META)
				return;
			if((counter.counterFlags &
			    XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META)
			   != 0){
				*value = counter.floatValue;
				*valid = true;
			}else if((counter.counterFlags &
			          XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META)
			         != 0){
				*value = (float)counter.uintValue;
				*valid = true;
			}
		};
		queryFrameTime(g.appCpuFrameTimePath,
			&g.appCpuFrameTimeMs, &g.appCpuFrameTimeValid);
		queryFrameTime(g.appGpuFrameTimePath,
			&g.appGpuFrameTimeMs, &g.appGpuFrameTimeValid);
	}
}

void
destroy(void)
{
#ifndef MIAMIVR_BRINGUP
	androidgame::SimulationReplayEndCaptureFrame(false);
#endif
	if(g.device != VK_NULL_HANDLE)
		vkDeviceWaitIdle(g.device);

	for(SwapchainImage &image : g.images){
		if(image.fence) vkDestroyFence(g.device, image.fence, nullptr);
		if(image.framebuffer) vkDestroyFramebuffer(g.device, image.framebuffer, nullptr);
		if(image.foveationView) vkDestroyImageView(g.device, image.foveationView, nullptr);
		if(image.view) vkDestroyImageView(g.device, image.view, nullptr);
		if(image.uniformMapped)
			vkUnmapMemory(g.device, image.uniformMemory);
		if(image.uniformBuffer)
			vkDestroyBuffer(g.device, image.uniformBuffer, nullptr);
		if(image.uniformMemory)
			vkFreeMemory(g.device, image.uniformMemory, nullptr);
	}
	g.images.clear();

	if(g.vertexBuffer) vkDestroyBuffer(g.device, g.vertexBuffer, nullptr);
	if(g.vertexMemory) vkFreeMemory(g.device, g.vertexMemory, nullptr);
	if(g.indexBuffer) vkDestroyBuffer(g.device, g.indexBuffer, nullptr);
	if(g.indexMemory) vkFreeMemory(g.device, g.indexMemory, nullptr);
	if(g.depthView) vkDestroyImageView(g.device, g.depthView, nullptr);
	if(g.depthImage) vkDestroyImage(g.device, g.depthImage, nullptr);
	if(g.depthMemory) vkFreeMemory(g.device, g.depthMemory, nullptr);
	if(g.pipeline) vkDestroyPipeline(g.device, g.pipeline, nullptr);
	if(g.pipelineLayout) vkDestroyPipelineLayout(g.device, g.pipelineLayout, nullptr);
	if(g.descriptorPool) vkDestroyDescriptorPool(g.device, g.descriptorPool, nullptr);
	if(g.descriptorSetLayout)
		vkDestroyDescriptorSetLayout(g.device, g.descriptorSetLayout, nullptr);
	if(g.renderPass) vkDestroyRenderPass(g.device, g.renderPass, nullptr);
	if(g.commandPool) vkDestroyCommandPool(g.device, g.commandPool, nullptr);

	if(g.debugFence) vkDestroyFence(g.device, g.debugFence, nullptr);
	if(g.debugStagingMapped) vkUnmapMemory(g.device, g.debugStagingMemory);
	if(g.debugStaging) vkDestroyBuffer(g.device, g.debugStaging, nullptr);
	if(g.debugStagingMemory) vkFreeMemory(g.device, g.debugStagingMemory, nullptr);

	if(g.pdaFence) vkDestroyFence(g.device, g.pdaFence, nullptr);
	if(g.pdaStagingMapped) vkUnmapMemory(g.device, g.pdaStagingMemory);
	if(g.pdaStaging) vkDestroyBuffer(g.device, g.pdaStaging, nullptr);
	if(g.pdaStagingMemory) vkFreeMemory(g.device, g.pdaStagingMemory, nullptr);
	if(g.pdaSwapchain) xrDestroySwapchain(g.pdaSwapchain);
	g.pdaImages.clear();

	if(g.debugSwapchain) xrDestroySwapchain(g.debugSwapchain);
	for(VkImageView v : g.spaceWarpMotionViews)
		if(v) vkDestroyImageView(g.device, v, nullptr);
	for(VkImageView v : g.spaceWarpDepthViews)
		if(v) vkDestroyImageView(g.device, v, nullptr);
	g.spaceWarpMotionViews.clear();
	g.spaceWarpDepthImages.clear();
	g.spaceWarpDepthViews.clear();
	g.spaceWarpDepthSupportsTransferDst = false;
	if(g.spaceWarpMotionSwapchain) xrDestroySwapchain(g.spaceWarpMotionSwapchain);
	if(g.spaceWarpDepthSwapchain) xrDestroySwapchain(g.spaceWarpDepthSwapchain);
	for(VkImageView v : g.depthLayerViews)
		if(v) vkDestroyImageView(g.device, v, nullptr);
	g.depthLayerImages.clear();
	g.depthLayerViews.clear();
	g.depthLayerSupportsTransferDst = false;
	if(g.depthLayerSwapchain) xrDestroySwapchain(g.depthLayerSwapchain);
	if(g.swapchain) xrDestroySwapchain(g.swapchain);
	for(int hand = 0; hand < 2; hand++){
		if(g.gripSpace[hand]) xrDestroySpace(g.gripSpace[hand]);
		if(g.aimSpace[hand]) xrDestroySpace(g.aimSpace[hand]);
		if(g.palmSpace[hand]) xrDestroySpace(g.palmSpace[hand]);
	}
	if(g.eyeGazeSpace) xrDestroySpace(g.eyeGazeSpace);
	if(g.viewSpace) xrDestroySpace(g.viewSpace);
	if(g.localSpace) xrDestroySpace(g.localSpace);
	if(g.space) xrDestroySpace(g.space);
	if(g.actionSet) xrDestroyActionSet(g.actionSet);
	if(g.onFootActionSet) xrDestroyActionSet(g.onFootActionSet);
	if(g.vehicleActionSet) xrDestroyActionSet(g.vehicleActionSet);
	if(g.session) xrDestroySession(g.session);
	if(g.device) vkDestroyDevice(g.device, nullptr);
	if(g.vkInstance) vkDestroyInstance(g.vkInstance, nullptr);
	if(g.instance) xrDestroyInstance(g.instance);

	g = State();
}

} // namespace xrvk
