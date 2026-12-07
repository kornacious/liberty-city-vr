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
	std::printf("PASS test-hrtf-profiles\n");
	return 0;
}
