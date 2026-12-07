#include "QuestAudioDsp.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace QuestAudioDsp;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

int main()
{
	// 1. Soft-knee limiter: exact linear passthrough below knee, monotonic compression above knee.
	check(SoftClipSample(0) == 0, "zero maps to zero");
	check(SoftClipSample(12345) == 12345, "linear passthrough positive");
	check(SoftClipSample(-12345) == -12345, "linear passthrough negative");
	check(SoftClipSample(kSoftClipKnee) == kSoftClipKnee, "exact at positive knee");
	check(SoftClipSample(-kSoftClipKnee) == -kSoftClipKnee, "exact at negative knee");

	const int16_t mid = SoftClipSample(32768);
	const int16_t high = SoftClipSample(90000);
	const int16_t huge = SoftClipSample(1000000);
	check(mid > kSoftClipKnee && mid < kSoftClipMax, "smooth compression at 0 dBFS");
	check(high > mid && high < kSoftClipMax, "monotonic compression above 0 dBFS");
	check(huge >= high && huge <= kSoftClipMax, "asymptotically bounded below int16 max");
	check(SoftClipSample(-90000) == -high, "odd symmetry for negative overload");

	// 2. Acoustic occlusion 1-pole LPF: bypass at 0, strong high-frequency rolloff at 1.
	const OcclusionParams clear = ComputeOcclusionParams(0.0f);
	check(clear.alpha == 1.0f && clear.gain == 1.0f, "zero occlusion is exact bypass");
	const OcclusionParams full = ComputeOcclusionParams(1.0f, 48000.0f);
	check(full.alpha > 0.05f && full.alpha < 0.25f, "full occlusion produces ~1.2 kHz LPF alpha");
	check(full.gain < 0.7f && full.gain > 0.5f, "full occlusion applies gentle gain attenuation");

	// High-frequency alternating signal (+1, -1, +1, -1) should be strongly attenuated by occluded LPF.
	OnePoleLowPass lpf;
	float peakOut = 0.0f;
	for(int i = 0; i < 64; ++i){
		const float in = (i & 1) ? -1.0f : 1.0f;
		const float out = lpf.Process(in, full.alpha);
		if(i >= 16) peakOut = std::max(peakOut, std::fabs(out));
	}
	check(peakOut < 0.2f, "occluded LPF strongly attenuates Nyquist energy");

	// NaN safety.
	const OcclusionParams nanOcc = ComputeOcclusionParams(std::numeric_limits<float>::quiet_NaN());
	check(nanOcc.alpha == 1.0f && nanOcc.gain == 1.0f, "NaN occlusion safely bypasses");

	// 2b. Distance-based air absorption (> 35 m).
	check(ComputeDistanceAirAbsorption(0.0f) == 0.0f, "near source has zero air absorption");
	check(ComputeDistanceAirAbsorption(35.0f) == 0.0f, "threshold 35m has zero air absorption");
	const float midAir = ComputeDistanceAirAbsorption(87.5f);
	const float farAir = ComputeDistanceAirAbsorption(200.0f);
	check(midAir > 0.15f && midAir < 0.30f, "mid-distance source has moderate air absorption");
	check(std::fabs(farAir - 0.45f) < 1e-5f, "far source caps air absorption at 0.45");
	check(ComputeDistanceAirAbsorption(std::numeric_limits<float>::quiet_NaN()) == 0.0f, "NaN distance safely returns 0");

	// 3. Diegetic dashboard radio stereo balance (LEFT-positive X, forward Y).
	const DashboardRadioGains center = ComputeDashboardRadioPan(0.0f, 1.0f);
	check(std::fabs(center.leftGain - center.rightGain) < 1e-5f, "centered dash has balanced L/R");
	const DashboardRadioGains leftDash = ComputeDashboardRadioPan(1.0f, 0.5f);
	check(leftDash.leftGain > leftDash.rightGain && leftDash.rightGain >= 0.35f, "dash to left boosts left while preserving stereo");
	const DashboardRadioGains rightDash = ComputeDashboardRadioPan(-1.0f, 0.5f);
	check(rightDash.rightGain > rightDash.leftGain, "dash to right boosts right");
	const DashboardRadioGains behind = ComputeDashboardRadioPan(0.0f, -1.0f);
	check(behind.leftGain < center.leftGain, "looking away gently attenuates dash radio");

	std::printf("PASS test-audio-dsp\n");
	return 0;
}
