#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "PipelineCacheIO.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static constexpr uint32_t kVendor = 0x5143u;
	static constexpr uint32_t kDevice = 0x0740u;
	static constexpr uint8_t kUuid[16] = {
		0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
		0x90, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0, 0xF0, 0x01
	};

	(void)rw::vulkan::validatePipelineCacheBlob(data, size, kVendor, kDevice, kUuid);

	// Also test with a matching V1 prefix so headerSize / length bounds are exercised.
	if(data && size >= 4 && size <= 4096){
		std::vector<uint8_t> buf(sizeof(rw::vulkan::PipelineCacheHeaderV1) + size);
		rw::vulkan::PipelineCacheHeaderV1 hdr{};
		std::memcpy(&hdr.headerSize, data, 4);
		hdr.headerVersion = rw::vulkan::kPipelineCacheHeaderVersionOne;
		hdr.vendorID = kVendor;
		hdr.deviceID = kDevice;
		std::memcpy(hdr.pipelineCacheUUID, kUuid, 16);
		std::memcpy(buf.data(), &hdr, sizeof(hdr));
		std::memcpy(buf.data() + sizeof(hdr), data, size);
		(void)rw::vulkan::validatePipelineCacheBlob(buf.data(), buf.size(), kVendor, kDevice, kUuid);
	}
	return 0;
}
