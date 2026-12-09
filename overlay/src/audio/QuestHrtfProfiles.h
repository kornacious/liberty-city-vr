#pragma once
#ifndef LIBERTYVR_QUEST_HRTF_PROFILES_H
#define LIBERTYVR_QUEST_HRTF_PROFILES_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace QuestHrtfProfiles {

enum HrtfHeadProfile
{
	HRTF_PROFILE_COMPACT = 0, // Smaller head (~0.88x ITD)
	HRTF_PROFILE_KEMAR   = 1, // Default MIT KEMAR (1.00x exact)
	HRTF_PROFILE_WIDE    = 2, // Larger head (~1.14x ITD)
	HRTF_PROFILE_CUSTOM  = 3, // User-supplied .hrir table (falls back to KEMAR)
	HRTF_PROFILE_COUNT   = 4
};

static constexpr uint32_t kExpectedSampleRate = 48000;
static constexpr uint32_t kExpectedResponses = 368;
static constexpr uint32_t kExpectedTaps = 144;
static constexpr size_t kHrirPayloadSamples = size_t(kExpectedResponses) * 2u * size_t(kExpectedTaps);
static constexpr size_t kHrirPayloadBytes = kHrirPayloadSamples * sizeof(int16_t);

struct HrirFileHeader
{
	char magic[8];          // "LCVRHRIR"
	uint32_t version;       // 1
	uint32_t sampleRate;    // 48000
	uint32_t responseCount; // 368
	uint32_t taps;          // 144
	uint32_t reserved[2];   // 0
};

static_assert(sizeof(HrirFileHeader) == 32, "HrirFileHeader must be 32 bytes");

struct CustomHrirTable
{
	std::vector<int16_t> samples; // [368][2][144] flattened
	bool loaded = false;

	int16_t At(int response, int ear, int tap) const
	{
		const size_t idx = (size_t(response) * 2u + size_t(ear)) * size_t(kExpectedTaps) + size_t(tap);
		return idx < samples.size() ? samples[idx] : int16_t(0);
	}
};

inline HrtfHeadProfile ClampProfile(int raw)
{
	if(raw < 0 || raw >= HRTF_PROFILE_COUNT)
		return HRTF_PROFILE_KEMAR;
	return static_cast<HrtfHeadProfile>(raw);
}

inline const char *ProfileName(HrtfHeadProfile profile)
{
	switch(ClampProfile(profile)){
	case HRTF_PROFILE_COMPACT: return "COMPACT HEAD";
	case HRTF_PROFILE_KEMAR:   return "STANDARD (KEMAR)";
	case HRTF_PROFILE_WIDE:    return "WIDE HEAD";
	case HRTF_PROFILE_CUSTOM:  return "CUSTOM HRIR";
	default:                   return "STANDARD (KEMAR)";
	}
}

inline float TimeScaleForProfile(HrtfHeadProfile profile)
{
	switch(ClampProfile(profile)){
	case HRTF_PROFILE_COMPACT: return 0.88f;
	case HRTF_PROFILE_WIDE:    return 1.14f;
	case HRTF_PROFILE_KEMAR:
	case HRTF_PROFILE_CUSTOM:
	default:                   return 1.0f;
	}
}

// Fractional tap lookup for head-size ITD time-scaling (1.0f = exact).
// Preserves causality and keeps out-of-range taps zero.
inline float SampleScaledTap(const float *taps, int count, int outTap, float timeScale)
{
	if(!taps || count <= 0 || outTap < 0 || outTap >= count)
		return 0.0f;
	if(std::fabs(timeScale - 1.0f) < 1e-4f)
		return taps[outTap];
	const float srcPos = float(outTap) / timeScale;
	if(srcPos < 0.0f || srcPos >= float(count - 1))
		return 0.0f;
	const int idx = int(srcPos);
	const float frac = srcPos - float(idx);
	// Normalize by 1/timeScale so DC energy stays consistent when stretching/compressing.
	const float val = taps[idx] + (taps[idx + 1] - taps[idx]) * frac;
	return val / timeScale;
}

inline bool IsSofaHdf5Header(const uint8_t *bytes, size_t len)
{
	static constexpr uint8_t kHdf5Magic[8] = { 0x89, 'H', 'D', 'F', '\r', '\n', 0x1A, '\n' };
	return bytes && len >= 8 && std::memcmp(bytes, kHdf5Magic, 8) == 0;
}

inline bool LoadCustomHrirFromMemory(const uint8_t *data, size_t size, CustomHrirTable &out, std::string *errorOut = nullptr)
{
	out.loaded = false;
	out.samples.clear();
	if(!data || size < 8){
		if(errorOut) *errorOut = "HRIR file is truncated.";
		return false;
	}
	if(IsSofaHdf5Header(data, size)){
		if(errorOut) *errorOut = "HDF5/SOFA container detected; convert to 48kHz .hrir table first.";
		return false;
	}
	if(size < sizeof(HrirFileHeader)){
		if(errorOut) *errorOut = "Incomplete HRIR header.";
		return false;
	}

	HrirFileHeader hdr{};
	std::memcpy(&hdr, data, sizeof(hdr));
	if(std::memcmp(hdr.magic, "LCVRHRIR", 8) != 0 || hdr.version != 1 ||
	   hdr.sampleRate != kExpectedSampleRate || hdr.responseCount != kExpectedResponses ||
	   hdr.taps != kExpectedTaps){
		if(errorOut) *errorOut = "Invalid or unsupported HRIR header (expected LCVRHRIR v1, 48kHz, 368x2x144).";
		return false;
	}

	if(size != sizeof(HrirFileHeader) + kHrirPayloadBytes){
		if(errorOut) *errorOut = "HRIR payload size mismatch.";
		return false;
	}

	std::vector<int16_t> buf(kHrirPayloadSamples);
	std::memcpy(buf.data(), data + sizeof(HrirFileHeader), kHrirPayloadBytes);
	out.samples = std::move(buf);
	out.loaded = true;
	return true;
}

inline bool LoadCustomHrirFile(const char *path, CustomHrirTable &out, std::string *errorOut = nullptr)
{
	out.loaded = false;
	out.samples.clear();
	if(!path || !path[0]){
		if(errorOut) *errorOut = "Empty HRIR path.";
		return false;
	}
	std::FILE *fp = std::fopen(path, "rb");
	if(!fp){
		if(errorOut) *errorOut = "Could not open HRIR file.";
		return false;
	}

	std::vector<uint8_t> raw(sizeof(HrirFileHeader) + kHrirPayloadBytes + 1u);
	const size_t got = std::fread(raw.data(), 1, raw.size(), fp);
	std::fclose(fp);
	return LoadCustomHrirFromMemory(raw.data(), got, out, errorOut);
}

inline bool WriteCustomHrirFile(const char *path, const int16_t *samples, size_t sampleCount)
{
	if(!path || !path[0] || !samples || sampleCount != kHrirPayloadSamples)
		return false;
	HrirFileHeader hdr{};
	std::memcpy(hdr.magic, "LCVRHRIR", 8);
	hdr.version = 1;
	hdr.sampleRate = kExpectedSampleRate;
	hdr.responseCount = kExpectedResponses;
	hdr.taps = kExpectedTaps;
	hdr.reserved[0] = 0;
	hdr.reserved[1] = 0;

	std::FILE *fp = std::fopen(path, "wb");
	if(!fp) return false;
	const bool ok =
		std::fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr) &&
		std::fwrite(samples, sizeof(int16_t), sampleCount, fp) == sampleCount &&
		std::fflush(fp) == 0;
	const bool closed = std::fclose(fp) == 0;
	return ok && closed;
}

} // namespace QuestHrtfProfiles

#endif
