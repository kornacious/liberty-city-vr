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

inline bool IsPico4OrQuest2(const char *manufacturer, const char *model, const char *device) {
	if (ContainsIgnoreCase(model, "Quest 2") || ContainsIgnoreCase(device, "hollywood"))
		return true;
	if (!IsPicoManufacturer(manufacturer))
		return false;
	// Pico 4 Pro (A8150 / PICO 4 Pro) keeps Quest 3 defaults.
	if (ContainsIgnoreCase(model, "A8150") || ContainsIgnoreCase(model, "Pro") ||
	    ContainsIgnoreCase(device, "A8150"))
		return false;
	return EqualsIgnoreCase(model, "A8110") ||
	       EqualsIgnoreCase(device, "PICOA8110") ||
	       ContainsIgnoreCase(model, "PICO 4");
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

inline bool IsCurrentAndroidPico4OrQuest2() {
	char manufacturer[128] = {};
	char model[128] = {};
	char device[128] = {};
	ReadAndroidProp("ro.product.manufacturer", manufacturer, sizeof(manufacturer));
	ReadAndroidProp("ro.product.model", model, sizeof(model));
	ReadAndroidProp("ro.product.device", device, sizeof(device));
	return IsPico4OrQuest2(manufacturer, model, device);
}
#else
inline bool IsCurrentAndroidPico() {
	return false;
}

inline bool IsCurrentAndroidPico4OrQuest2() {
	return false;
}
#endif

} // namespace StandaloneDeviceProfile
