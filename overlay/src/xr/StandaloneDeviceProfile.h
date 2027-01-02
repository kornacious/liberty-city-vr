#pragma once

#include <cctype>
#include <cstddef>
#include <cstring>

#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

namespace StandaloneDeviceProfile {

inline bool EqualsIgnoreCase(const char *a, const char *b) {
	if (!a || !b)
		return false;
	while (*a && *b) {
		if (std::tolower(static_cast<unsigned char>(*a)) !=
		    std::tolower(static_cast<unsigned char>(*b)))
			return false;
		++a;
		++b;
	}
	return *a == '\0' && *b == '\0';
}

inline bool ContainsIgnoreCase(const char *haystack, const char *needle) {
	if (!haystack || !needle || !*needle)
		return false;
	const size_t needleLen = std::strlen(needle);
	for (const char *p = haystack; *p; ++p) {
		size_t i = 0;
		while (i < needleLen && p[i] &&
		       std::tolower(static_cast<unsigned char>(p[i])) ==
		           std::tolower(static_cast<unsigned char>(needle[i]))) {
			++i;
		}
		if (i == needleLen)
			return true;
	}
	return false;
}

inline bool IsPicoManufacturer(const char *manufacturer) {
	return manufacturer &&
	       (ContainsIgnoreCase(manufacturer, "Pico") ||
	        ContainsIgnoreCase(manufacturer, "Bytedance"));
}

inline bool IsPicoRuntime(const char *runtimeName, const char *manufacturer) {
	return (runtimeName && ContainsIgnoreCase(runtimeName, "Pico")) ||
	       IsPicoManufacturer(manufacturer);
}

// PICO OS 5.x (Pico(XRT)) advertises XR_META_foveation_eye_tracked in its
// instance extension list even on non-eye-tracked devices like Pico 4 (A8110),
// and its xrGetSystemProperties implementation dereferences a null eye-tracker
// pointer when XrSystemFoveationEyeTrackedPropertiesMETA is chained.
inline bool AllowsMetaEyeTrackedFoveation(const char *runtimeName, const char *manufacturer) {
	return !IsPicoRuntime(runtimeName, manufacturer);
}

// Monado / WiVRn's IPC client (ipc_send_device_set_haptic_output_locked) packs
// value.pcm.sample_rate (e.g. 4000 Hz) as the IPC payload float count instead of
// value.pcm.buffer_size, reading past the caller's sample buffer and triggering
// an IPC framing mismatch ("wrong size '24', expected '16000'") that disconnects
// the OpenXR client. Fall back to standard XR_TYPE_HAPTIC_VIBRATION on Monado/WiVRn.
inline bool AllowsHapticPcmExtension(const char *runtimeName) {
	if (!runtimeName || !*runtimeName)
		return true;
	return !ContainsIgnoreCase(runtimeName, "WiVRn") &&
	       !ContainsIgnoreCase(runtimeName, "Monado");
}

inline bool IsPico4Ultra(const char *manufacturer, const char *model, const char *device) {
	if (!IsPicoManufacturer(manufacturer))
		return false;
	return EqualsIgnoreCase(model, "A9210") ||
	       EqualsIgnoreCase(device, "PICOA9210") ||
	       ContainsIgnoreCase(model, "PICO 4 Ultra") ||
	       ContainsIgnoreCase(model, "Ultra");
}

inline bool IsPico4OrQuest2(const char *manufacturer, const char *model, const char *device) {
	if (ContainsIgnoreCase(model, "Quest 2") || ContainsIgnoreCase(device, "hollywood"))
		return true;
	if (!IsPicoManufacturer(manufacturer))
		return false;
	// Pico 4 Ultra (A9210 / Snapdragon XR2 Gen 2) keeps Quest 3 graphics defaults.
	// Pico 4 (A8110) and Pico 4 Pro (A8150) both run Snapdragon XR2 Gen 1 (Adreno 650).
	if (IsPico4Ultra(manufacturer, model, device))
		return false;
	return EqualsIgnoreCase(model, "A8110") ||
	       EqualsIgnoreCase(device, "PICOA8110") ||
	       EqualsIgnoreCase(model, "A8150") ||
	       EqualsIgnoreCase(device, "PICOA8150") ||
	       ContainsIgnoreCase(model, "PICO 4");
}

inline int DefaultRefreshRateHz(const char *manufacturer, const char *model, const char *device) {
	// Quest 2, Pico 4, Pico 4 Pro, and Pico 4 Ultra default to 90 Hz.
	// Quest 3 / Quest 3S default to 120 Hz.
	if (IsPico4OrQuest2(manufacturer, model, device) ||
	    IsPico4Ultra(manufacturer, model, device) ||
	    IsPicoManufacturer(manufacturer))
		return 90;
	return 120;
}

#ifdef __ANDROID__
inline void ReadAndroidProp(const char *name, char *out, size_t outSize) {
	if (!out || outSize == 0)
		return;
	out[0] = '\0';
	char buf[PROP_VALUE_MAX] = {};
	const int len = __system_property_get(name, buf);
	if (len > 0) {
		const size_t copyLen = static_cast<size_t>(len) < (outSize - 1)
			? static_cast<size_t>(len)
			: (outSize - 1);
		std::memcpy(out, buf, copyLen);
		out[copyLen] = '\0';
	}
}

inline bool IsCurrentAndroidPico() {
	char manufacturer[128] = {};
	ReadAndroidProp("ro.product.manufacturer", manufacturer, sizeof(manufacturer));
	return IsPicoManufacturer(manufacturer);
}

inline bool CurrentAndroidAllowsMetaEyeTrackedFoveation() {
	return !IsCurrentAndroidPico();
}

inline bool IsCurrentAndroidPico4OrQuest2() {
	char manufacturer[128] = {};
	char model[128] = {};
	char device[128] = {};
	ReadAndroidProp("ro.product.manufacturer", manufacturer, sizeof(manufacturer));
	ReadAndroidProp("ro.product.model", model, sizeof(model));
	ReadAndroidProp("ro.product.device", device, sizeof(device));
	return IsPico4OrQuest2(manufacturer, model, device);
}

inline int CurrentAndroidDefaultRefreshRateHz() {
	char manufacturer[128] = {};
	char model[128] = {};
	char device[128] = {};
	ReadAndroidProp("ro.product.manufacturer", manufacturer, sizeof(manufacturer));
	ReadAndroidProp("ro.product.model", model, sizeof(model));
	ReadAndroidProp("ro.product.device", device, sizeof(device));
	return DefaultRefreshRateHz(manufacturer, model, device);
}
#else
inline bool IsCurrentAndroidPico() {
	return false;
}

inline bool CurrentAndroidAllowsMetaEyeTrackedFoveation() {
	return true;
}

inline bool IsCurrentAndroidPico4OrQuest2() {
	return false;
}

inline int CurrentAndroidDefaultRefreshRateHz() {
	return 72;
}
#endif

} // namespace StandaloneDeviceProfile
