#include "VrStickResponse.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

namespace {

bool
Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

void
TestClampAndSanitization()
{
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();

	assert(Near(VrStickResponse::ClampDeadzone(0.01f), 0.05f));
	assert(Near(VrStickResponse::ClampDeadzone(0.12f), 0.12f));
	assert(Near(VrStickResponse::ClampDeadzone(0.85f), 0.30f));
	assert(Near(VrStickResponse::ClampDeadzone(nan), 0.12f));
	assert(Near(VrStickResponse::ClampDeadzone(inf), 0.12f));

	assert(Near(VrStickResponse::ClampCurveExponent(0.2f), 1.0f));
	assert(Near(VrStickResponse::ClampCurveExponent(1.6f), 1.6f));
	assert(Near(VrStickResponse::ClampCurveExponent(9.0f), 2.5f));
	assert(Near(VrStickResponse::ClampCurveExponent(nan), 1.0f));

	float x = 1.0f, y = 1.0f;
	VrStickResponse::ApplyRadialResponse(nan, 0.5f, 0.12f, 1.0f, &x, &y);
	assert(x == 0.0f && y == 0.0f);
	VrStickResponse::ApplyRadialResponse(0.5f, inf, 0.12f, 1.0f, &x, &y);
	assert(x == 0.0f && y == 0.0f);
	// Null outputs must not crash.
	VrStickResponse::ApplyRadialResponse(0.5f, 0.5f, 0.12f, 1.0f, nullptr, nullptr);
	assert(VrStickResponse::ApplyAxisResponse(nan, 0.12f, 1.0f) == 0.0f);
}

void
TestRadialDeadzoneContinuity()
{
	const float dz = 0.12f;
	float x = 0.0f, y = 0.0f;

	// Inside and at deadzone edge -> exact zero.
	VrStickResponse::ApplyRadialResponse(0.0f, 0.0f, dz, 1.0f, &x, &y);
	assert(x == 0.0f && y == 0.0f);
	VrStickResponse::ApplyRadialResponse(0.08f, 0.08f, dz, 1.0f, &x, &y); // mag ~= 0.113 < 0.12
	assert(x == 0.0f && y == 0.0f);
	VrStickResponse::ApplyRadialResponse(dz, 0.0f, dz, 1.0f, &x, &y);
	assert(x == 0.0f && y == 0.0f);

	// Just past deadzone edge -> smooth near-zero output (no legacy 0 -> 0.30 jump).
	VrStickResponse::ApplyRadialResponse(dz + 0.002f, 0.0f, dz, 1.0f, &x, &y);
	assert(x > 0.0f && x < 0.01f && Near(y, 0.0f));

	// Full deflection cardinal -> exact unit magnitude.
	VrStickResponse::ApplyRadialResponse(1.0f, 0.0f, dz, 1.0f, &x, &y);
	assert(Near(x, 1.0f) && Near(y, 0.0f));
	VrStickResponse::ApplyRadialResponse(0.0f, -1.0f, dz, 1.0f, &x, &y);
	assert(Near(x, 0.0f) && Near(y, -1.0f));

	// Full corner diagonal (1, 1) -> normalized to unit circle preserving 45 deg angle.
	VrStickResponse::ApplyRadialResponse(1.0f, 1.0f, dz, 1.0f, &x, &y);
	const float diag = std::sqrt(0.5f);
	assert(Near(x, diag) && Near(y, diag));
	assert(Near(std::sqrt(x * x + y * y), 1.0f));
}

void
TestRadialExpoCurveAndMonotonicity()
{
	const float dz = 0.15f;
	float prevLin = -1.0f;
	float prevExpo = -1.0f;

	for(int step = 0; step <= 100; ++step){
		const float raw = step * 0.01f;
		float lx = 0.0f, ly = 0.0f;
		float ex = 0.0f, ey = 0.0f;
		VrStickResponse::ApplyRadialResponse(raw, 0.0f, dz, 1.0f, &lx, &ly);
		VrStickResponse::ApplyRadialResponse(raw, 0.0f, dz, 1.8f, &ex, &ey);
		assert(lx >= prevLin - 1e-6f);
		assert(ex >= prevExpo - 1e-6f);
		if(raw > dz + 0.02f && raw < 0.98f){
			// Expo > 1.0 yields finer low-speed control than linear.
			assert(ex < lx);
		}
		prevLin = lx;
		prevExpo = ex;
	}
	assert(Near(prevLin, 1.0f));
	assert(Near(prevExpo, 1.0f));
}

void
TestAxisResponse()
{
	assert(VrStickResponse::ApplyAxisResponse(0.10f, 0.12f, 1.0f) == 0.0f);
	assert(VrStickResponse::ApplyAxisResponse(-0.12f, 0.12f, 1.0f) == 0.0f);

	const float pos = VrStickResponse::ApplyAxisResponse(0.56f, 0.12f, 1.0f);
	const float neg = VrStickResponse::ApplyAxisResponse(-0.56f, 0.12f, 1.0f);
	assert(Near(pos, 0.5f));
	assert(Near(neg, -0.5f));

	const float expo = VrStickResponse::ApplyAxisResponse(0.56f, 0.12f, 2.0f);
	assert(Near(expo, 0.25f));
	assert(Near(VrStickResponse::ApplyAxisResponse(1.0f, 0.12f, 2.0f), 1.0f));
	assert(Near(VrStickResponse::ApplyAxisResponse(-1.0f, 0.12f, 2.0f), -1.0f));
}

void
TestCapacitiveHandPoseMath()
{
	// Without capacitive touch sensors, analog trigger passes through directly.
	assert(Near(VrStickResponse::ComputeTriggerPoseWeight(0.0f, false, false), 0.0f));
	assert(Near(VrStickResponse::ComputeTriggerPoseWeight(0.5f, false, false), 0.5f));
	assert(Near(VrStickResponse::ComputeTriggerPoseWeight(1.0f, false, false), 1.0f));

	// With capacitive sensors: finger lifted -> 0.0, touched -> 0.26, full pull -> 1.0.
	assert(Near(VrStickResponse::ComputeTriggerPoseWeight(0.0f, false, true), 0.0f));
	assert(Near(VrStickResponse::ComputeTriggerPoseWeight(0.0f, true, true), 0.26f));
	const float mid = VrStickResponse::ComputeTriggerPoseWeight(0.5f, true, true);
	assert(mid > 0.26f && mid < 1.0f);
	assert(Near(VrStickResponse::ComputeTriggerPoseWeight(1.0f, true, true), 1.0f));
	// Analog pull still bends finger even if runtime drops touch bit mid-squeeze.
	assert(VrStickResponse::ComputeTriggerPoseWeight(0.4f, false, true) > 0.5f);

	// Thumbs-up requires capacitive sensors, thumb lifted, and grip engaged.
	assert(Near(VrStickResponse::ComputeThumbsUpWeight(1.0f, false, false), 0.0f));
	assert(Near(VrStickResponse::ComputeThumbsUpWeight(1.0f, true, true), 0.0f));
	assert(Near(VrStickResponse::ComputeThumbsUpWeight(0.2f, false, true), 0.0f));
	const float partialThumb = VrStickResponse::ComputeThumbsUpWeight(0.575f, false, true);
	assert(Near(partialThumb, 0.5f));
	assert(Near(VrStickResponse::ComputeThumbsUpWeight(0.95f, false, true), 1.0f));
}

} // namespace

int
main()
{
	TestClampAndSanitization();
	TestRadialDeadzoneContinuity();
	TestRadialExpoCurveAndMonotonicity();
	TestAxisResponse();
	TestCapacitiveHandPoseMath();
	std::printf("test-stick-response: all assertions passed\n");
	return 0;
}
