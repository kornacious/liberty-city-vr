#include <cstddef>
#include <cstdint>
#include <vector>

#include "lzokay.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if(!data || size == 0)
		return 0;

	// Cap output buffer at 64 KiB so maliciously crafted high-ratio streams remain bounded.
	std::vector<uint8_t> out(65536);
	std::size_t outSize = 0;
	(void)lzokay::decompress(data, size, out.data(), out.size(), outSize);

	// Also exercise tight output buffers to verify OutputOverrun handling.
	if(size >= 2){
		const std::size_t tinyCap = static_cast<std::size_t>(data[0] & 0x3Fu) + 1u;
		std::vector<uint8_t> tinyOut(tinyCap);
		std::size_t tinySize = 0;
		(void)lzokay::decompress(data + 1, size - 1, tinyOut.data(), tinyOut.size(), tinySize);
	}
	return 0;
}
