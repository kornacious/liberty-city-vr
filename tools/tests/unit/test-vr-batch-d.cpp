#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "NativeStreamMixer.h"
#include "QuestAudioDsp.h"
#include "QuestAudioRt.h"

namespace {

int gFailures = 0;

void Check(bool cond, const char *expr, int line)
{
	if(!cond){
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		++gFailures;
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

void TestSpscRing()
{
	QuestAudioRt::SpscRing<int, 8> ring;
	CHECK(ring.Size() == 0);
	int v = -1;
	CHECK(!ring.Pop(v));

	for(int i = 0; i < 8; ++i)
		CHECK(ring.Push(i + 10));
	CHECK(ring.Size() == 8);
	CHECK(!ring.Push(99)); // full

	for(int round = 0; round < 4; ++round){
		for(int i = 0; i < 4; ++i){
			CHECK(ring.Pop(v));
			CHECK(v == round * 4 + i + 10);
		}
		for(int i = 0; i < 4; ++i)
			CHECK(ring.Push((round + 2) * 4 + i + 10));
	}
	ring.Clear();
	CHECK(ring.Size() == 0);
	CHECK(!ring.Pop(v));
}

void TestAtomicPoseRingAndHeadDelta()
{
	QuestAudioRt::AtomicPoseRing ring;
	QuestAudioRt::AtomicPoseRing::Snapshot snap;
	CHECK(!ring.Read(snap));

	// Unnormalized identity quaternion should normalize cleanly.
	const float baseRaw[4] = { 0.0f, 0.0f, 0.0f, 2.5f };
	ring.Publish(baseRaw, 1000);
	CHECK(ring.Read(snap));
	CHECK(snap.valid);
	CHECK(snap.timeNs == 1000);
	CHECK(std::fabs(snap.quat[3] - 1.0f) < 1e-5f);

	// Head turns LEFT by +90 deg around OpenXR +Y axis: q = (0, +sin(45), 0, cos(45)).
	const float s45 = std::sqrt(0.5f);
	const float liveQuat[4] = { 0.0f, s45, 0.0f, s45 };
	const float aheadGta[3] = { 0.0f, 5.0f, 0.0f }; // Y = forward in GTA listener space
	float rotated[3] = {};
	QuestAudioRt::RotateListenerVectorByHeadDelta(aheadGta, snap.quat, liveQuat, rotated);
	// Sound that was straight ahead should now be directly to the RIGHT (-X in LEFT-positive GTA coords).
	CHECK(std::fabs(rotated[0] - (-5.0f)) < 1e-3f);
	CHECK(std::fabs(rotated[1]) < 1e-3f);
	CHECK(std::fabs(rotated[2]) < 1e-3f);

	// Identity delta preserves vector exactly.
	float same[3] = {};
	QuestAudioRt::RotateListenerVectorByHeadDelta(aheadGta, liveQuat, liveQuat, same);
	CHECK(std::fabs(same[0] - aheadGta[0]) < 1e-4f);
	CHECK(std::fabs(same[1] - aheadGta[1]) < 1e-4f);
	CHECK(std::fabs(same[2] - aheadGta[2]) < 1e-4f);
}

void TestStereoOutputResampler()
{
	constexpr float kTwoPi = 6.28318530718f;
	// 1. 48 kHz passthrough exact match.
	{
		QuestAudioRt::StereoOutputResampler rs;
		rs.Configure(48000);
		int32_t phase = 0;
		std::vector<int16_t> out(256 * 2, 0);
		rs.Render(out.data(), 256, [&](int16_t *dst, int32_t n) {
			for(int32_t i = 0; i < n; ++i){
				dst[i * 2] = int16_t((phase + i) * 10);
				dst[i * 2 + 1] = int16_t(-(phase + i) * 10);
			}
			phase += n;
		});
		CHECK(out[20] == 100 && out[21] == -100);
		CHECK(phase == 256);
	}

	// 2. 44.1 kHz downsample and 96 kHz upsample preserve 440 Hz sine wave amplitude & continuity.
	for(int32_t rate : { 44100, 96000 }){
		QuestAudioRt::StereoOutputResampler rs;
		rs.Configure(rate);
		uint64_t srcSample = 0;
		std::vector<int16_t> out(1024 * 2, 0);
		rs.Render(out.data(), 1024, [&](int16_t *dst, int32_t n) {
			for(int32_t i = 0; i < n; ++i){
				const float s = std::sin(kTwoPi * 440.0f * float(srcSample++) / 48000.0f);
				dst[i * 2] = int16_t(s * 16000.0f);
				dst[i * 2 + 1] = int16_t(-s * 16000.0f);
			}
		});
		int32_t peak = 0;
		int32_t maxStep = 0;
		for(int i = 1; i < 1024; ++i){
			peak = std::max(peak, std::abs(int32_t(out[i * 2])));
			maxStep = std::max(maxStep, std::abs(int32_t(out[i * 2]) - int32_t(out[(i - 1) * 2])));
			CHECK(std::abs(int32_t(out[i * 2]) + int32_t(out[i * 2 + 1])) <= 2); // L == -R preserved
		}
		CHECK(peak > 14000 && peak <= 16500);
		CHECK(maxStep < 2500); // no discontinuities or clicks
	}
}

void TestTimeConstantAndBlockSizeInvariance()
{
	// Verify per-sample dialogue ducking in NativeStreamMixer converges identically
	// regardless of burst size (96-frame AAudio vs 960-frame SDL).
	auto runDuck = [](int32_t burstSize) -> float {
		NativeStreamMixer::Engine eng;
		eng.ResetAll();
		eng.Slot(1).Prepare(0, 10000, false, false);
		std::vector<float> dlg(2400 * 2, 0.25f);
		std::atomic<bool> stop{false};
		eng.Slot(1).PushFrames(dlg.data(), 2400, stop);
		std::vector<int32_t> bus(size_t(burstSize) * 2u, 0);
		for(int32_t done = 0; done < 1920; done += burstSize)
			eng.MixIntoBus(bus.data(), burstSize, false);
		return eng.CurrentDialogueDuckGain();
	};

	const float duck96  = runDuck(96);
	const float duck960 = runDuck(960);
	CHECK(duck96 < 0.72f && duck96 > 0.48f);
	CHECK(std::fabs(duck96 - duck960) < 0.005f);

	// Also verify TimeConstantAlpha formula directly.
	const float a1 = QuestAudioRt::TimeConstantAlpha(0.050f, 0.050f);
	CHECK(std::fabs(a1 - (1.0f - std::exp(-1.0f))) < 1e-5f);
}

void TestNativeStreamMixerSpatialRadioAndHeadroom()
{
	NativeStreamMixer::Engine eng;
	eng.ResetAll();
	eng.SetVolume(0, 1.20f, 0.80f);
	eng.Slot(0).Prepare(0, 5000, false, false);

	constexpr int32_t N = 512;
	constexpr float kTwoPi = 6.28318530718f;
	std::vector<float> tone(size_t(N) * 2u, 0.0f);
	for(int i = 0; i < N; ++i){
		const float s = 0.5f * std::sin(kTwoPi * 1000.0f * float(i) / 48000.0f);
		tone[size_t(i) * 2u] = s;
		tone[size_t(i) * 2u + 1u] = s;
	}
	std::atomic<bool> stop{false};
	eng.Slot(0).PushFrames(tone.data(), N, stop);

	std::vector<int32_t> mix(size_t(N) * 2u, 0);
	std::vector<float> radioL(size_t(N), 0.0f);
	std::vector<float> radioR(size_t(N), 0.0f);
	int32_t radioFrames = 0;
	const uint64_t epoch0 = eng.MixEpoch();
	eng.MixIntoBus(mix.data(), N, false, radioL.data(), radioR.data(), &radioFrames);
	CHECK(eng.MixEpoch() == epoch0 + 1u);
	CHECK(radioFrames == N);
	// Mix buffer should remain zero when Slot 0 is extracted for HRTF spatialization.
	CHECK(mix[100] == 0 && mix[101] == 0);
	// Verify 1.20f ipsilateral headroom > 0.80f contralateral gain.
	float maxL = 0.0f, maxR = 0.0f;
	for(int i = 0; i < N; ++i){
		maxL = std::max(maxL, std::fabs(radioL[size_t(i)]));
		maxR = std::max(maxR, std::fabs(radioR[size_t(i)]));
	}
	CHECK(maxL > maxR * 1.35f);
	CHECK(maxL > 18000.0f); // 0.5 * 1.20 * 32767 ~= 19660

	// Precomputed Goertzel 16-band EQ should peak around 1 kHz (bands 6..9).
	float bands[16] = {};
	CHECK(eng.GetSpectrum(0, bands));
	int peakBand = 0;
	for(int b = 1; b < 16; ++b)
		if(bands[b] > bands[peakBand]) peakBand = b;
	CHECK(peakBand >= 6 && peakBand <= 9);
	CHECK(bands[peakBand] > 0.4f);
}

void TestReverbSmoothGlide()
{
	QuestAudioDsp::StereoFdnReverb rev;
	rev.Reset();
	const float openSky[5] = { 50.0f, 50.0f, 50.0f, 50.0f, 50.0f };
	const float tunnel[5]  = { 3.0f, 3.0f, 3.0f, 3.0f, 3.5f };
	rev.ConfigureFromProbe(openSky);
	CHECK(rev.wetGain < 1e-5f);

	rev.ConfigureFromProbeSmooth(tunnel);
	// Must NOT snap immediately to targetWetGain before processing samples.
	CHECK(rev.wetGain < 1e-5f);
	CHECK(rev.targetWetGain > 0.20f);
	CHECK(rev.IsActive());

	float outL = 0.0f, outR = 0.0f;
	for(int i = 0; i < 4800; ++i) // 100 ms glide
		rev.Process(0.0f, 0.0f, outL, outR);
	CHECK(rev.wetGain > rev.targetWetGain * 0.65f);
	CHECK(rev.wetGain < rev.targetWetGain);
}

void TestStereoSubBassHaptics()
{
	constexpr float kTwoPi = 6.28318530718f;
	// 1. Left-only 55 Hz explosion.
	QuestAudioDsp::SubBassHapticDetector det;
	det.Reset();
	QuestAudioDsp::SubBassHapticDetector::StereoResult deepRes{};
	for(int i = 0; i < 4000; ++i){
		const float s = 0.9f * std::sin(kTwoPi * 48.0f * float(i) / 48000.0f);
		const auto r = det.ProcessStereo(s, 0.0f);
		if(r.left >= deepRes.left) deepRes = r;
	}
	CHECK(deepRes.left > 0.35f);
	CHECK(deepRes.right == 0.0f);

	// 2. Right-only 110 Hz punch.
	det.Reset();
	QuestAudioDsp::SubBassHapticDetector::StereoResult punchRes{};
	for(int i = 0; i < 4000; ++i){
		const float s = 0.9f * std::sin(kTwoPi * 108.0f * float(i) / 48000.0f);
		const auto r = det.ProcessStereo(0.0f, s);
		if(r.right >= punchRes.right) punchRes = r;
	}
	CHECK(punchRes.right > 0.15f);
	CHECK(punchRes.left == 0.0f);
	// Dominant frequency estimate should distinguish deep 48 Hz rumble from 108 Hz thump.
	CHECK(deepRes.freqHz + 8.0f < punchRes.freqHz);
}

void TestCabinOcclusionAndDirectionalCone()
{
	// Continuous vehicle cabin occlusion.
	CHECK(QuestAudioDsp::ComputeVehicleCabinOcclusion(false, 0, 0, false) == 0.0f);
	const float sealed = QuestAudioDsp::ComputeVehicleCabinOcclusion(true, 0, 0, false);
	const float ajar   = QuestAudioDsp::ComputeVehicleCabinOcclusion(true, 0, 1, false);
	const float noWind = QuestAudioDsp::ComputeVehicleCabinOcclusion(true, 0, 0, true);
	const float noDoor = QuestAudioDsp::ComputeVehicleCabinOcclusion(true, 1, 0, false);
	const float stripped = QuestAudioDsp::ComputeVehicleCabinOcclusion(true, 2, 1, true);
	CHECK(sealed > 0.55f);
	CHECK(ajar < sealed && ajar > noDoor);
	CHECK(noWind < sealed && noWind > 0.35f);
	CHECK(noDoor < sealed && noDoor > 0.30f);
	CHECK(stripped < 0.10f);

	// Directional emitter cone.
	const float emitterPos[3] = { 0.0f, 10.0f, 0.0f };
	const float listenerPos[3] = { 0.0f, 0.0f, 0.0f };
	const float facingListener[3] = { 0.0f, -1.0f, 0.0f };
	const float perpendicular[3]  = { 1.0f,  0.0f, 0.0f };
	const float facingAway[3]     = { 0.0f,  1.0f, 0.0f };

	float lpfFront = -1.0f, lpfSide = -1.0f, lpfBack = -1.0f;
	const float gFront = QuestAudioDsp::ComputeDirectionalConeGain(
		emitterPos, facingListener, listenerPos, 90.0f, 200.0f, 0.50f, &lpfFront);
	const float gSide = QuestAudioDsp::ComputeDirectionalConeGain(
		emitterPos, perpendicular, listenerPos, 90.0f, 200.0f, 0.50f, &lpfSide);
	const float gBack = QuestAudioDsp::ComputeDirectionalConeGain(
		emitterPos, facingAway, listenerPos, 90.0f, 200.0f, 0.50f, &lpfBack);

	CHECK(std::fabs(gFront - 1.0f) < 1e-4f && lpfFront == 0.0f);
	CHECK(gSide < gFront && gSide > gBack);
	CHECK(std::fabs(gBack - 0.50f) < 1e-4f && lpfBack > lpfSide && lpfSide > 0.0f);
}

} // namespace

int main()
{
	TestSpscRing();
	TestAtomicPoseRingAndHeadDelta();
	TestStereoOutputResampler();
	TestTimeConstantAndBlockSizeInvariance();
	TestNativeStreamMixerSpatialRadioAndHeadroom();
	TestReverbSmoothGlide();
	TestStereoSubBassHaptics();
	TestCabinOcclusionAndDirectionalCone();

	if(gFailures != 0){
		std::fprintf(stderr, "test-vr-batch-d: %d failure(s)\n", gFailures);
		return 1;
	}
	std::printf("test-vr-batch-d: all Batch D audio checks passed\n");
	return 0;
}
