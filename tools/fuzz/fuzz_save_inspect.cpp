#include <cstddef>
#include <cstdint>
#include <cstring>

#include "QuestSaveCompatibility.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if(!data)
		return 0;
	size_t cursor = 0;
	const questsave::Profile profile = questsave::Inspect(
		[data, size, &cursor](void *out, size_t count) -> size_t {
			if(cursor >= size)
				return 0;
			const size_t avail = size - cursor;
			const size_t n = count < avail ? count : avail;
			if(n > 0) {
				std::memcpy(out, data + cursor, n);
				cursor += n;
			}
			return n;
		});
	char msg[128];
	(void)questsave::DescribeMismatch(profile, false, 1, msg, sizeof(msg));
	(void)questsave::DescribeMismatch(profile, true, 1, msg, sizeof(msg));
	return 0;
}
