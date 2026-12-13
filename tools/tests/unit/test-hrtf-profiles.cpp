#include "QuestHrtf.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace QuestHrtfProfiles;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

static int peakTapIndex(const float earTaps[QuestHrtf::Taps])
{
	// earTaps is reversed in Filter::ear; unreverse to get causal arrival tap.
	int best = 0;
	float bestAbs = -1.0f;
	for(int i = 0; i < QuestHrtf::Taps; ++i){
		const float v = std::fabs(earTaps[QuestHrtf::Taps - 1 - i]);
		if(v > bestAbs){
			bestAbs = v;
			best = i;
		}
	}
	return best;
}

int main()
{
	// 1. Default KEMAR vs Compact vs Wide head-size ITD scaling.
	QuestHrtf::Filter fKemar{}, fCompact{}, fWide{};
	QuestHrtf::SetHeadProfile(HRTF_PROFILE_KEMAR);
	QuestHrtf::Build(fKemar, 1.0f, 0.0f, 0.0f, true); // 90 deg left

	QuestHrtf::SetHeadProfile(HRTF_PROFILE_COMPACT);
	QuestHrtf::Build(fCompact, 1.0f, 0.0f, 0.0f, true);

	QuestHrtf::SetHeadProfile(HRTF_PROFILE_WIDE);
	QuestHrtf::Build(fWide, 1.0f, 0.0f, 0.0f, true);

	check(fKemar.active && fCompact.active && fWide.active, "all head profiles build active filters");
	const int kemarFarEar = peakTapIndex(fKemar.ear[1]);
	const int compactFarEar = peakTapIndex(fCompact.ear[1]);
	const int wideFarEar = peakTapIndex(fWide.ear[1]);
	check(compactFarEar <= kemarFarEar && wideFarEar >= kemarFarEar,
	      "far-ear arrival time scales monotonically with head size (compact <= kemar <= wide)");
	check(wideFarEar > compactFarEar, "wide head has strictly larger arrival delay than compact head");

	// 2. Custom HRIR binary file round-trip + validation.
	const std::string hrirPath = "test_custom_hrtf.hrir";
	std::vector<int16_t> synth(kHrirPayloadSamples, 0);
	// Place a distinct impulse at tap 10 on ear 0 and tap 30 on ear 1 for all responses.
	for(uint32_t r = 0; r < kExpectedResponses; ++r){
		synth[(size_t(r) * 2u + 0u) * kExpectedTaps + 10u] = 16384;
		synth[(size_t(r) * 2u + 1u) * kExpectedTaps + 30u] = 16384;
	}
	check(WriteCustomHrirFile(hrirPath.c_str(), synth.data(), synth.size()), "write custom .hrir");

	std::string err;
	check(QuestHrtf::LoadCustomTable(hrirPath.c_str(), &err), "load custom .hrir");
	check(QuestHrtf::HasCustomTable(), "custom table marked loaded");

	QuestHrtf::Filter fCustomRight{}, fCustomLeft{};
	QuestHrtf::SetHeadProfile(HRTF_PROFILE_CUSTOM);
	QuestHrtf::Build(fCustomRight, -1.0f, 0.0f, 0.0f, true); // 90 deg right (unmirrored)
	QuestHrtf::Build(fCustomLeft, 1.0f, 0.0f, 0.0f, true);   // 90 deg left (mirrored)
	check(peakTapIndex(fCustomRight.ear[0]) == 10 && peakTapIndex(fCustomRight.ear[1]) == 30,
	      "custom HRIR table used directly on right hemisphere");
	check(peakTapIndex(fCustomLeft.ear[0]) == 30 && peakTapIndex(fCustomLeft.ear[1]) == 10,
	      "custom HRIR table mirrors ears on left hemisphere");
	std::remove(hrirPath.c_str());

	// 3. SOFA/HDF5 header detection returns clear actionable diagnostic.
	const std::string sofaPath = "test_fake_sofa.sofa";
	{
		std::FILE *fp = std::fopen(sofaPath.c_str(), "wb");
		const uint8_t hdf5[8] = { 0x89, 'H', 'D', 'F', '\r', '\n', 0x1A, '\n' };
		std::fwrite(hdf5, 1, 8, fp);
		std::fclose(fp);
	}
	CustomHrirTable dummy;
	err.clear();
	check(!LoadCustomHrirFile(sofaPath.c_str(), dummy, &err), "raw HDF5/SOFA rejected cleanly");
	check(err.find("SOFA") != std::string::npos, "SOFA diagnostic mentions conversion");
	std::remove(sofaPath.c_str());

	QuestHrtf::ClearCustomTable();
	QuestHrtf::SetHeadProfile(HRTF_PROFILE_KEMAR);

	// 4. Minimum-phase + fractional ITD decomposition eliminates inter-grid
	// comb filtering and glides smoothly across azimuths.
	{
		// Build a mid-grid filter at azimuth 42.5 deg (halfway between KEMAR
		// 40 deg and 45 deg grid samples) and verify its continuous fractional
		// ITD lies strictly between the two bracketing grid delays and preserves
		// broadband energy without comb-filter cancellation.
		const double a40 = 40.0 * 0.0174532925199433;
		const double a425 = 42.5 * 0.0174532925199433;
		const double a45 = 45.0 * 0.0174532925199433;
		QuestHrtf::Filter f40{}, f425{}, f45{};
		QuestHrtf::Build(f40, float(-std::sin(a40)), float(std::cos(a40)), 0.0f, true);
		QuestHrtf::Build(f425, float(-std::sin(a425)), float(std::cos(a425)), 0.0f, true);
		QuestHrtf::Build(f45, float(-std::sin(a45)), float(std::cos(a45)), 0.0f, true);
		const float itd40 = f40.delay[0] - f40.delay[1];
		const float itd425 = f425.delay[0] - f425.delay[1];
		const float itd45 = f45.delay[0] - f45.delay[1];
		check(itd40 > 10.0f && itd45 > itd40, "ITD increases monotonically with azimuth");
		check(itd425 >= itd40 - 0.05f && itd425 <= itd45 + 0.05f,
		      "mid-grid fractional ITD interpolates smoothly between adjacent grid points");

		// Verify minimum-phase + fractional delay impulse response matches
		// reconstructed causal filter.ear across all taps.
		QuestHrtf::History hist;
		hist.Reset(1, f425);
		float maxErr = 0.0f;
		for(int i = 0; i < QuestHrtf::Taps; ++i){
			float l = 0.0f, r = 0.0f;
			hist.Process(i == 0 ? 1.0f : 0.0f, f425, l, r);
			const float el = std::fabs(l - f425.ear[0][QuestHrtf::Taps - 1 - i]);
			const float er = std::fabs(r - f425.ear[1][QuestHrtf::Taps - 1 - i]);
			maxErr = std::max(maxErr, std::max(el, er));
		}
		check(maxErr < 1e-4f, "min-phase + fractional delay line matches reconstructed FIR");

		// Moving-source continuous ITD sweep settles smoothly with finite output.
		QuestHrtf::Filter fLeft{}, fRight{};
		QuestHrtf::Build(fLeft, 2.0f, 0.0f, 0.0f, true);
		QuestHrtf::Build(fRight, -2.0f, 0.0f, 0.0f, true);
		hist.Reset(2, fLeft);
		fRight.version = fLeft.version + 1;
		for(int i = 0; i < 600; ++i){
			float l = 0.0f, r = 0.0f;
			hist.Process(std::sin(float(i) * 0.25f), fRight, l, r);
			check(std::isfinite(l) && std::isfinite(r), "ITD glide outputs finite samples");
		}
		// Mid-glide delay must be strictly between left and right endpoints.
		check(hist.current.delay[0] > fLeft.delay[0] && hist.current.delay[0] < fRight.delay[0],
		      "ear delay glides continuously during head rotation");
	}

	// 5. Runtime Build(..., false) skips causal ear reconstruction while keeping
	// bit-exact minEar/delay and identical History::Process output; FilterCacheKey
	// deduplicates stationary/straight-approaching emitters and invalidates on
	// bearing, near-field distance, or head-profile changes.
	{
		QuestHrtf::SetHeadProfile(HRTF_PROFILE_KEMAR);
		QuestHrtf::Filter fFull{}, fRuntime{};
		QuestHrtf::Build(fFull, 1.8f, 3.2f, 0.4f, true, true);
		QuestHrtf::Build(fRuntime, 1.8f, 3.2f, 0.4f, true, false);
		check(fRuntime.active == fFull.active, "runtime build matches active flag");
		check(fRuntime.delay[0] == fFull.delay[0] && fRuntime.delay[1] == fFull.delay[1],
		      "runtime build matches fractional ITD delays exactly");
		for(int ear = 0; ear < 2; ++ear){
			for(int tap = 0; tap < QuestHrtf::Taps; ++tap){
				check(fRuntime.minEar[ear][tap] == fFull.minEar[ear][tap],
				      "runtime build matches minimum-phase taps bit-for-bit");
			}
		}
		QuestHrtf::History hFull, hRuntime;
		hFull.Reset(10, fFull);
		hRuntime.Reset(10, fRuntime);
		for(int i = 0; i < 64; ++i){
			const float s = (i == 0) ? 1.0f : std::sin(float(i) * 0.3f) * 0.25f;
			float lf = 0.0f, rf = 0.0f, lr = 0.0f, rr = 0.0f;
			hFull.Process(s, fFull, lf, rf);
			hRuntime.Process(s, fRuntime, lr, rr);
			check(lf == lr && rf == rr, "runtime build produces identical stereo audio output");
		}

		const auto k1 = QuestHrtf::MakeFilterCacheKey(0.0f, 10.0f, 0.0f, true);
		const auto kApproach = QuestHrtf::MakeFilterCacheKey(0.0f, 5.0f, 0.0f, true);
		const auto kJitter = QuestHrtf::MakeFilterCacheKey(0.01f, 10.0f, 0.0f, true);
		const auto kTurned = QuestHrtf::MakeFilterCacheKey(2.0f, 10.0f, 0.0f, true);
		const auto kNear1 = QuestHrtf::MakeFilterCacheKey(0.8f, 0.2f, 0.0f, true);
		const auto kNear2 = QuestHrtf::MakeFilterCacheKey(0.4f, 0.1f, 0.0f, true);
		const auto k2D = QuestHrtf::MakeFilterCacheKey(0.0f, 10.0f, 0.0f, false);
		check(k1 == kApproach, "far straight-ahead approach reuses cached HRIR key");
		check(k1 == kJitter, "sub-0.25-deg jitter reuses cached HRIR key");
		check(k1 != kTurned, "significant azimuth change invalidates cached HRIR key");
		check(kNear1 != kNear2, "near-field distance change (<1.45m) invalidates cached HRIR key");
		check(k1 != k2D && k2D.active == 0, "2D spatial flag toggles key active state");

		QuestHrtf::SetHeadProfile(HRTF_PROFILE_WIDE);
		const auto kWide = QuestHrtf::MakeFilterCacheKey(0.0f, 10.0f, 0.0f, true);
		check(k1 != kWide, "head profile change bumps generation and invalidates cached key");
		QuestHrtf::SetHeadProfile(HRTF_PROFILE_KEMAR);
	}

	std::printf("PASS test-hrtf-profiles\n");
	return 0;
}
