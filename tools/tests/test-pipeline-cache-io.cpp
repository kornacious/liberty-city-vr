#include "PipelineCacheIO.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace rw::vulkan;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

int main()
{
	const uint32_t vendor = 0x10DE;
	const uint32_t device = 0x2684;
	const uint8_t uuid[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
	const uint8_t otherUuid[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,99};

	PipelineCacheHeaderV1 hdr{};
	hdr.headerSize = sizeof(PipelineCacheHeaderV1);
	hdr.headerVersion = kPipelineCacheHeaderVersionOne;
	hdr.vendorID = vendor;
	hdr.deviceID = device;
	std::memcpy(hdr.pipelineCacheUUID, uuid, 16);

	std::vector<uint8_t> blob(sizeof(hdr) + 64, 0xAB);
	std::memcpy(blob.data(), &hdr, sizeof(hdr));

	check(validatePipelineCacheBlob(blob.data(), blob.size(), vendor, device, uuid), "valid cache header accepted");
	check(!validatePipelineCacheBlob(blob.data(), sizeof(hdr) - 1, vendor, device, uuid), "truncated blob rejected");
	check(!validatePipelineCacheBlob(blob.data(), blob.size(), vendor + 1, device, uuid), "mismatched vendor rejected");
	check(!validatePipelineCacheBlob(blob.data(), blob.size(), vendor, device + 1, uuid), "mismatched device rejected");
	check(!validatePipelineCacheBlob(blob.data(), blob.size(), vendor, device, otherUuid), "mismatched UUID rejected");

	hdr.headerVersion = 2;
	std::memcpy(blob.data(), &hdr, sizeof(hdr));
	check(!validatePipelineCacheBlob(blob.data(), blob.size(), vendor, device, uuid), "unsupported header version rejected");

	hdr.headerVersion = kPipelineCacheHeaderVersionOne;
	std::memcpy(blob.data(), &hdr, sizeof(hdr));

	const std::string path = "test_vk_pipeline_cache.bin";
	std::remove(path.c_str());
	check(writePipelineCacheFileAtomic(path.c_str(), blob.data(), blob.size()), "atomic write succeeds");

	std::vector<uint8_t> loaded;
	check(readPipelineCacheFile(path.c_str(), loaded), "read back succeeds");
	check(loaded == blob, "round-trip bytes match");

	// Overwrite atomically with new payload.
	blob.back() = 0x55;
	check(writePipelineCacheFileAtomic(path.c_str(), blob.data(), blob.size()), "atomic overwrite succeeds");
	check(readPipelineCacheFile(path.c_str(), loaded) && loaded == blob, "overwrite round-trip matches");

	std::remove(path.c_str());
	std::printf("PASS test-pipeline-cache-io\n");
	return 0;
}
