#include "QuestAudioDsp.h"
#include "QuestHrtf.h"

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

	// 4. 4-point Hermite cubic interpolation: exact at endpoints, tighter sine accuracy than linear.
	check(std::fabs(HermiteInterpolate(1.0f, 2.0f, 3.0f, 4.0f, 0.0f) - 2.0f) < 1e-5f, "Hermite t=0 exact");
	check(std::fabs(HermiteInterpolate(1.0f, 2.0f, 3.0f, 4.0f, 1.0f) - 3.0f) < 1e-5f, "Hermite t=1 exact");
	{
		const float w = 0.55f;
		const float ym1 = std::sin(-w), y0 = std::sin(0.0f), y1 = std::sin(w), y2 = std::sin(2.0f * w);
		const float exact = std::sin(0.5f * w);
		const float linErr = std::fabs(0.5f * (y0 + y1) - exact);
		const float hermErr = std::fabs(HermiteInterpolate(ym1, y0, y1, y2, 0.5f) - exact);
		check(hermErr < linErr * 0.25f, "Hermite cubic error strictly beats linear interpolation");
	}

	// 5. Pure-LPF air absorption alpha (no broadband attenuation).
	check(ComputeAirAbsorptionAlpha(20.0f) == 1.0f, "close source has bypass air alpha");
	const float farAlpha = ComputeAirAbsorptionAlpha(120.0f);
	check(farAlpha > 0.1f && farAlpha < 0.7f, "far source rolls off high frequencies");

	// 6. Dynamic 4-line stereo FDN room reverb driven by 5-ray acoustic probe.
	{
		StereoFdnReverb rev;
		const float openSky[5] = { 50.0f, 50.0f, 50.0f, 50.0f, 50.0f };
		const float alley[5] = { 6.0f, 6.0f, 45.0f, 45.0f, 50.0f };
		const float tunnel[5] = { 5.0f, 5.0f, 6.0f, 6.0f, 4.0f };
		rev.ConfigureFromProbe(openSky);
		check(rev.wetGain == 0.0f && !rev.IsActive(), "open sky keeps FDN reverb dry");
		rev.ConfigureFromProbe(alley);
		const float alleyWet = rev.wetGain;
		check(alleyWet > 0.02f, "alley engages moderate FDN reverb");
		rev.ConfigureFromProbe(tunnel);
		check(rev.wetGain > alleyWet && rev.feedback > 0.65f && rev.feedback <= 0.82f,
		      "enclosed tunnel produces stronger FDN wet gain and longer bounded RT60");
		float maxOut = 0.0f;
		float tailOut = 0.0f;
		for(int i = 0; i < 6000; ++i){
			const float in = (i == 0) ? 10000.0f : 0.0f;
			float oL = 0.0f, oR = 0.0f;
			rev.Process(in, in, oL, oR);
			check(std::isfinite(oL) && std::isfinite(oR), "FDN output remains finite");
			maxOut = std::max(maxOut, std::max(std::fabs(oL), std::fabs(oR)));
			if(i >= 5500) tailOut = std::max(tailOut, std::max(std::fabs(oL), std::fabs(oR)));
		}
		check(maxOut > 500.0f && maxOut < 25000.0f, "FDN produces bounded wet impulse response");
		check(tailOut < maxOut * 0.6f, "FDN impulse tail decays stably");
	}

	// 7. Sub-bass <120 Hz audio-haptic detector: ignores 4 kHz tone, detects 60 Hz rumble.
	{
		SubBassHapticDetector det;
		float hiMax = 0.0f;
		for(int i = 0; i < 2400; ++i){
			const float s = std::sin(6.2831853f * 4000.0f * float(i) / 48000.0f);
			hiMax = std::max(hiMax, det.ProcessSample(s));
		}
		check(hiMax == 0.0f, "4 kHz treble does not trigger sub-bass audio-haptics");
		det.Reset();
		float loMax = 0.0f;
		for(int i = 0; i < 4800; ++i){
			const float s = 0.9f * std::sin(6.2831853f * 60.0f * float(i) / 48000.0f);
			loMax = std::max(loMax, det.ProcessSample(s));
		}
		check(loMax > 0.3f && loMax <= 1.0f, "60 Hz sub-bass triggers audio-haptic rumble");
	}

	// 8. HRTF dirty-skip settling & near-field ILD boost.
	{
		QuestHrtf::Filter farLeft, nearLeft;
		QuestHrtf::Build(farLeft, 5.0f, 0.0f, 0.0f, true);
		QuestHrtf::Build(nearLeft, 0.4f, 0.0f, 0.0f, true);
		check(farLeft.active && nearLeft.active, "HRTF filters built");
		auto earEnergy = [](const QuestHrtf::Filter &f, int ear) {
			double sum = 0.0;
			for(int t = 0; t < QuestHrtf::Taps; ++t) sum += double(f.ear[ear][t]) * f.ear[ear][t];
			return sum;
		};
		const double farRatio = earEnergy(farLeft, 0) / std::max(1e-9, earEnergy(farLeft, 1));
		const double nearRatio = earEnergy(nearLeft, 0) / std::max(1e-9, earEnergy(nearLeft, 1));
		check(nearRatio > farRatio * 1.15, "near-field (<1.4m) strengthens ipsilateral ILD");

		QuestHrtf::History hist;
		hist.Reset(1, farLeft);
		check(hist.settleRemaining == 0, "freshly reset history starts settled");
		float l = 0.0f, r = 0.0f;
		nearLeft.version = farLeft.version + 1;
		hist.Process(0.5f, nearLeft, l, r);
		check(hist.settleRemaining == 1199, "filter version change triggers 25ms smoothing window");
		for(int i = 0; i < 1200; ++i)
			hist.Process(0.1f, nearLeft, l, r);
		check(hist.settleRemaining == 0, "stationary voice settles to read-only fast path");
		check(std::isfinite(l) && std::isfinite(r), "settled fast path outputs finite audio");
	}

	std::printf("PASS test-audio-dsp\n");
	return 0;
}
