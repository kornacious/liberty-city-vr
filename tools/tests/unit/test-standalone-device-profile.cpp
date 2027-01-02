#include "../../../overlay/src/xr/StandaloneDeviceProfile.h"

#include <cstdio>

namespace {

int gFailures = 0;

void Expect(bool actual, bool expected, const char *label) {
	if (actual != expected) {
		std::fprintf(stderr, "FAIL %s: expected %d got %d\n",
		             label, expected ? 1 : 0, actual ? 1 : 0);
		++gFailures;
	}
}

} // namespace

int main() {
	using namespace StandaloneDeviceProfile;

	Expect(IsPico4OrQuest2("Oculus", "Quest 2", "hollywood"), true,
	       "Meta Quest 2 by model+device");
	Expect(IsPico4OrQuest2("Meta", "Meta Quest 2", "monterey"), true,
	       "Meta Quest 2 by model");
	Expect(IsPico4OrQuest2("Meta", "Quest 3", "eureka"), false,
	       "Meta Quest 3 keeps Quest 3 defaults");
	Expect(IsPico4OrQuest2("Oculus", "Quest 3S", "panther"), false,
	       "Meta Quest 3S keeps Quest 3 defaults");

	Expect(IsPico4OrQuest2("Pico", "A8110", "PICOA8110"), true,
	       "Pico 4 A8110");
	Expect(IsPico4OrQuest2("Bytedance", "PICO 4", "phoenix"), true,
	       "Pico 4 Bytedance PICO 4");
	Expect(IsPico4OrQuest2("Pico", "A8150", "PICOA8150"), true,
	       "Pico 4 Pro A8150 uses XR2 Gen 1 baseline defaults");
	Expect(IsPico4OrQuest2("Pico", "PICO 4 Pro", "phoenix_pro"), true,
	       "Pico 4 Pro label uses XR2 Gen 1 baseline defaults");
	Expect(IsPico4OrQuest2("Pico", "A9210", "PICOA9210"), false,
	       "Pico 4 Ultra A9210 keeps Quest 3 graphics defaults");
	Expect(IsPico4OrQuest2("Bytedance", "PICO 4 Ultra", "phoenix_ultra"), false,
	       "Pico 4 Ultra label keeps Quest 3 graphics defaults");
	Expect(IsPico4Ultra("Pico", "A9210", "PICOA9210"), true,
	       "IsPico4Ultra matches A9210");
	Expect(IsPico4Ultra("Bytedance", "PICO 4 Ultra", "phoenix_ultra"), true,
	       "IsPico4Ultra matches PICO 4 Ultra");
	Expect(IsPico4Ultra("Pico", "A8110", "PICOA8110"), false,
	       "IsPico4Ultra rejects Pico 4 A8110");
	Expect(IsPico4OrQuest2("Generic", "A8110", "A8110"), false,
	       "Non-Pico manufacturer with A8110 does not match Pico 4");

	Expect(DefaultRefreshRateHz("Meta", "Quest 3", "eureka") == 120, true,
	       "Quest 3 defaults to 120 Hz");
	Expect(DefaultRefreshRateHz("Oculus", "Quest 3S", "panther") == 120, true,
	       "Quest 3S defaults to 120 Hz");
	Expect(DefaultRefreshRateHz("Oculus", "Quest 2", "hollywood") == 90, true,
	       "Quest 2 defaults to 90 Hz");
	Expect(DefaultRefreshRateHz("Pico", "A8110", "PICOA8110") == 90, true,
	       "Pico 4 defaults to 90 Hz");
	Expect(DefaultRefreshRateHz("Pico", "PICO 4 Pro", "phoenix_pro") == 90, true,
	       "Pico 4 Pro defaults to 90 Hz");
	Expect(DefaultRefreshRateHz("Bytedance", "PICO 4 Ultra", "A9210") == 90, true,
	       "Pico 4 Ultra defaults to 90 Hz");

	Expect(IsPicoRuntime("Pico(XRT) by Pico et al '99d719953'", "Meta"), true,
	       "Pico OpenXR runtime name");
	Expect(IsPicoRuntime("Oculus OpenXR", "Pico"), true,
	       "Pico manufacturer fallback");
	Expect(IsPicoRuntime("Bytedance OpenXR", "Bytedance"), true,
	       "Bytedance manufacturer fallback");
	Expect(IsPicoRuntime("Oculus Mobile OpenXR", "Meta"), false,
	       "Meta Quest runtime stays non-Pico");

	Expect(AllowsMetaEyeTrackedFoveation("Pico(XRT) by Pico et al '99d719953'", "Pico"), false,
	       "Pico runtime disables XR_META_foveation_eye_tracked");
	Expect(AllowsMetaEyeTrackedFoveation("Bytedance OpenXR", "Bytedance"), false,
	       "Bytedance runtime disables XR_META_foveation_eye_tracked");
	Expect(AllowsMetaEyeTrackedFoveation("Oculus Mobile OpenXR", "Meta"), true,
	       "Meta Quest runtime allows XR_META_foveation_eye_tracked");

	Expect(AllowsHapticPcmExtension("WiVRn"), false,
	       "WiVRn runtime disables XR_FB_haptic_pcm (Monado IPC framing bug)");
	Expect(AllowsHapticPcmExtension("Monado(XRT) by Collabora et al"), false,
	       "Monado runtime disables XR_FB_haptic_pcm (IPC framing bug)");
	Expect(AllowsHapticPcmExtension("Oculus Mobile OpenXR"), true,
	       "Meta Quest runtime allows XR_FB_haptic_pcm");
	Expect(AllowsHapticPcmExtension("SteamVR/OpenXR"), true,
	       "SteamVR runtime allows XR_FB_haptic_pcm");

	if (gFailures != 0) {
		std::fprintf(stderr, "Total failures: %d\n", gFailures);
		return 1;
	}
	std::printf("test-standalone-device-profile: all 31 assertions passed.\n");
	return 0;
}
