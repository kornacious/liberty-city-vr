#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "QuestAstcCache.h"
#include "QuestBc7Cache.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if(!data || size == 0)
		return 0;

	// Fuzz BC7 container index parser.
	QuestBc7Cache::Index bc7;
	std::unordered_map<std::string, QuestBc7Cache::Entry> loaded;
	bc7.ParseFromBuffer(data, size, loaded);

	// Fuzz standalone DX10 BC7 DDS parser.
	QuestBc7Cache::DdsBc7Image dds;
	QuestBc7Cache::ParseDdsBc7(data, size, dds);

	// Fuzz D3D8 alpha range analyzer used by ASTC v1 cache fallback.
	uint8_t minA = 0, maxA = 255;
	QuestAstcCache::AnalyzeD3d8AlphaRange(data, size, minA, maxA);

	// Prefixed magic mutations for deeper branch coverage.
	if(size >= 16){
		std::vector<uint8_t> prefixed(size + 8);
		std::memcpy(prefixed.data(), "LCVBC7_1", 8);
		std::memcpy(prefixed.data() + 8, data, size);
		bc7.ParseFromBuffer(prefixed.data(), prefixed.size(), loaded);
	}
	return 0;
}
