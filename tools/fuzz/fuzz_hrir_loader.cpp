#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "QuestHrtfProfiles.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	QuestHrtfProfiles::CustomHrirTable table;
	std::string error;
	const bool loaded = QuestHrtfProfiles::LoadCustomHrirFromMemory(data, size, table, &error);
	if(loaded){
		// Exercise boundary lookups if an input satisfies the full LCVRHRIR v1 contract.
		volatile int16_t sink = table.At(0, 0, 0);
		sink = table.At(int(QuestHrtfProfiles::kExpectedResponses) - 1, 1, int(QuestHrtfProfiles::kExpectedTaps) - 1);
		(void)sink;
	}

	// Also exercise header-prefixed mutations so libFuzzer/smoke runner reaches deep validation paths.
	if(data && size >= 8 && size < 4096){
		std::vector<uint8_t> prefixed(sizeof(QuestHrtfProfiles::HrirFileHeader) + size, 0);
		std::memcpy(prefixed.data(), "LCVRHRIR", 8);
		std::memcpy(prefixed.data() + 8, data, std::min(size, prefixed.size() - 8));
		(void)QuestHrtfProfiles::LoadCustomHrirFromMemory(prefixed.data(), prefixed.size(), table, &error);
	}
	return 0;
}
