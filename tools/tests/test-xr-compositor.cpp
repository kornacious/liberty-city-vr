#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "XrMath.h"
#include "TheaterAnchor.h"
#include "XrReferenceSpacePolicy.h"
#include "vulkan/vkvrs_pattern.h"

static int gFailures = 0;

static void
check(bool cond, const char *msg)
{
	if(!cond){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		++gFailures;
	}
}

static bool
nearf(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

static void
testInfiniteProjection(void)
{
	XrFovf fov = { -0.8f, 0.8f, 0.7f, -0.7f };
	const XrMath::Mat4 pInf = XrMath::projectionFromFov(fov, XrMath::kProjectionNearZ, XrMath::kProjectionFarZ);
	const XrMath::Mat4 pZero = XrMath::projectionFromFov(fov, 0.05f, 0.0f);
	check(std::isinf(XrMath::kProjectionFarZ) && XrMath::kProjectionFarZ > 0.0f,
	      "kProjectionFarZ is +infinity");
	for(int i = 0; i < 16; ++i)
		check(nearf(pInf.m[i], pZero.m[i]), "infinite projection matches farZ=0 projection");
	// A point at z_eye = -nearZ maps to clip depth 0.0; z_eye = -infinity maps to 1.0.
	const float zNearClip = pInf.m[10] * (-XrMath::kProjectionNearZ) + pInf.m[14];
	const float wNearClip = pInf.m[11] * (-XrMath::kProjectionNearZ);
	check(nearf(zNearClip / wNearClip, 0.0f, 1e-5f), "near plane maps to Vulkan depth 0");
}

static void
testCurvedTheaterGeometry(void)
{
	XrMath::TheaterAnchor anchor;
	// Provisional (unlatched) VIEW-space pose sits at z = -2.0; cylinder axis at radius 3.0 sits at z = +1.0.
	const float radius = 3.0f;
	const XrPosef provCyl = anchor.cylinderPose(radius);
	check(nearf(provCyl.position.x, 0.0f) && nearf(provCyl.position.y, 0.0f) &&
	      nearf(provCyl.position.z, 1.0f), "provisional cylinder axis sits at z = radius - 2.0");

	// Latched 90 degrees left (yaw = +pi/2 -> forward = -X): screen at (-2, 1.6, 0), cylinder axis at (+1, 1.6, 0).
	XrView views[2] = {};
	const float yaw = 1.5707963f;
	views[0].pose.orientation = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
	views[1].pose.orientation = views[0].pose.orientation;
	views[0].pose.position = { 0.0f, 1.6f, 0.0f };
	views[1].pose.position = { 0.0f, 1.6f, 0.0f };
	const XrViewStateFlags tracked =
		XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT |
		XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
	anchor.update((XrSpace)0x1234, views, tracked, true);
	check(anchor.valid, "theater anchor latches when focused and tracked");
	const XrPosef quadPose = anchor.layerPose();
	const XrPosef cylPose = anchor.cylinderPose(radius);
	check(nearf(quadPose.position.x, -2.0f, 1e-3f) && nearf(quadPose.position.z, 0.0f, 1e-3f),
	      "latched quad centre sits 2m in front of yawed head");
	check(nearf(cylPose.position.x, 1.0f, 1e-3f) && nearf(cylPose.position.y, 1.6f, 1e-3f) &&
	      nearf(cylPose.position.z, 0.0f, 1e-3f),
	      "latched cylinder axis sits 3m behind quad apex along local +Z");

	const float angle = XrMath::TheaterAnchor::cylinderCentralAngle(radius, 2.56f);
	const float aspect = XrMath::TheaterAnchor::cylinderAspectRatio(2.56f, 1.44f);
	const float impliedHeight = radius * angle / aspect;
	check(nearf(impliedHeight, 1.44f, 1e-4f), "cylinder radius*angle/aspect reproduces 1.44m height");
}

static void
testReferenceSpacePolicy(void)
{
	const XrReferenceSpaceType allThree[] = {
		XR_REFERENCE_SPACE_TYPE_LOCAL,
		XR_REFERENCE_SPACE_TYPE_STAGE,
		XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR,
	};
	check(XrPolicy::selectPrimaryReferenceSpace(allThree, 3, true) ==
	      XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR,
	      "LOCAL_FLOOR preferred when allowed and supported");
	check(XrPolicy::selectPrimaryReferenceSpace(allThree, 3, false) ==
	      XR_REFERENCE_SPACE_TYPE_STAGE,
	      "STAGE chosen when LOCAL_FLOOR disallowed");

	const XrReferenceSpaceType localOnly[] = { XR_REFERENCE_SPACE_TYPE_LOCAL };
	check(XrPolicy::selectPrimaryReferenceSpace(localOnly, 1, true) ==
	      XR_REFERENCE_SPACE_TYPE_LOCAL,
	      "LOCAL fallback when neither LOCAL_FLOOR nor STAGE available");
}

static void
testVrsRadialPattern(void)
{
	using namespace rw::vulkan::vrs;
	uint32_t tw = 0, th = 0;
	chooseTexelSize(8, 8, 32, 32, &tw, &th);
	check(tw == 16 && th == 16, "prefers 16x16 texel size inside [8..32]");
	chooseTexelSize(32, 32, 64, 64, &tw, &th);
	check(tw == 32 && th == 32, "clamps texel size up to min 32x32");
	check(attachmentDimension(1920, 16) == 120 && attachmentDimension(1081, 16) == 68,
	      "attachmentDimension rounds up cleanly");

	const float centers[2][2] = { { 0.5f, 0.5f }, { 0.5f, 0.5f } };
	std::vector<uint8_t> off, med, high;
	buildStereoRadialPattern(32, 32, 0, centers, off);
	check(off.size() == 2u * 32u * 32u, "stereo VRS buffer allocates 2 layers");
	bool all1x1 = true;
	for(uint8_t c : off)
		if(c != kRate1x1) all1x1 = false;
	check(all1x1, "level 0 (OFF) produces all 1x1 shading rates");

	buildStereoRadialPattern(32, 32, 2, centers, med);
	buildStereoRadialPattern(32, 32, 3, centers, high);
	// Centre pixel must stay 1x1; corner pixel must drop to 2x2.
	const size_t centreIdx = 16u * 32u + 16u;
	const size_t cornerIdx = 0u;
	check(med[centreIdx] == kRate1x1 && high[centreIdx] == kRate1x1,
	      "foveated centre stays full 1x1 resolution");
	check(med[cornerIdx] == kRate2x2 && high[cornerIdx] == kRate2x2,
	      "foveated corner uses 2x2 shading rate");
	// HIGH should coarse-shade strictly more tiles than MEDIUM.
	int medCoarse = 0, highCoarse = 0;
	for(uint8_t c : med) if(c != kRate1x1) ++medCoarse;
	for(uint8_t c : high) if(c != kRate1x1) ++highCoarse;
	check(highCoarse > medCoarse && medCoarse > 0,
	      "HIGH foveation shades more peripheral tiles coarsely than MEDIUM");

	// Shifted gaze centre moves the 1x1 sweet spot.
	const float shifted[2][2] = { { 0.25f, 0.25f }, { 0.75f, 0.75f } };
	std::vector<uint8_t> gaze;
	buildStereoRadialPattern(32, 32, 3, shifted, gaze);
	check(gaze[8u * 32u + 8u] == kRate1x1, "left-eye shifted gaze centre is 1x1");
	check(gaze[32u * 32u + 24u * 32u + 24u] == kRate1x1, "right-eye shifted gaze centre is 1x1");
}

int
main(void)
{
	testInfiniteProjection();
	testCurvedTheaterGeometry();
	testReferenceSpacePolicy();
	testVrsRadialPattern();
	if(gFailures != 0){
		std::fprintf(stderr, "%d failure(s)\n", gFailures);
		return 1;
	}
	std::printf("test-xr-compositor: all checks passed\n");
	return 0;
}
