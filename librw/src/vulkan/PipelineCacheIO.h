#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rw {
namespace vulkan {

// Standard Vulkan 1.0+ VkPipelineCacheHeaderVersionOne layout (32 bytes, little-endian).
struct PipelineCacheHeaderV1 {
	uint32_t headerSize;
	uint32_t headerVersion;
	uint32_t vendorID;
	uint32_t deviceID;
	uint8_t pipelineCacheUUID[16];
};

static_assert(sizeof(PipelineCacheHeaderV1) == 32, "VkPipelineCacheHeaderVersionOne must be 32 bytes");

static constexpr size_t kMaxPipelineCacheBytes = 32u * 1024u * 1024u;
static constexpr uint32_t kPipelineCacheHeaderVersionOne = 1u;

inline bool
validatePipelineCacheBlob(const uint8_t *data, size_t size,
                          uint32_t expectedVendorID,
                          uint32_t expectedDeviceID,
                          const uint8_t expectedUUID[16])
{
	if(!data || !expectedUUID)
		return false;
	if(size < sizeof(PipelineCacheHeaderV1) || size > kMaxPipelineCacheBytes)
		return false;
	PipelineCacheHeaderV1 header{};
	std::memcpy(&header, data, sizeof(header));
	if(header.headerSize < sizeof(PipelineCacheHeaderV1) || header.headerSize > size)
		return false;
	if(header.headerVersion != kPipelineCacheHeaderVersionOne)
		return false;
	if(header.vendorID != expectedVendorID || header.deviceID != expectedDeviceID)
		return false;
	if(std::memcmp(header.pipelineCacheUUID, expectedUUID, 16) != 0)
		return false;
	return true;
}

inline bool
readPipelineCacheFile(const char *path, std::vector<uint8_t> &out)
{
	out.clear();
	if(!path || !path[0])
		return false;
	std::FILE *fp = std::fopen(path, "rb");
	if(!fp)
		return false;
	if(std::fseek(fp, 0, SEEK_END) != 0){
		std::fclose(fp);
		return false;
	}
	const long len = std::ftell(fp);
	if(len < (long)sizeof(PipelineCacheHeaderV1) || (size_t)len > kMaxPipelineCacheBytes){
		std::fclose(fp);
		return false;
	}
	if(std::fseek(fp, 0, SEEK_SET) != 0){
		std::fclose(fp);
		return false;
	}
	out.resize((size_t)len);
	const size_t got = std::fread(out.data(), 1, out.size(), fp);
	std::fclose(fp);
	if(got != out.size()){
		out.clear();
		return false;
	}
	return true;
}

inline bool
writePipelineCacheFileAtomic(const char *path, const uint8_t *data, size_t size)
{
	if(!path || !path[0] || !data || size < sizeof(PipelineCacheHeaderV1) || size > kMaxPipelineCacheBytes)
		return false;
	const std::string tmpPath = std::string(path) + ".tmp";
	std::FILE *fp = std::fopen(tmpPath.c_str(), "wb");
	if(!fp)
		return false;
	const size_t written = std::fwrite(data, 1, size, fp);
	const int flushed = std::fflush(fp);
	const int closed = std::fclose(fp);
	if(written != size || flushed != 0 || closed != 0){
		std::remove(tmpPath.c_str());
		return false;
	}
	// On Windows, std::rename fails if destination exists; remove destination first.
	std::remove(path);
	if(std::rename(tmpPath.c_str(), path) != 0){
		std::remove(tmpPath.c_str());
		return false;
	}
	return true;
}

} // namespace vulkan
} // namespace rw
