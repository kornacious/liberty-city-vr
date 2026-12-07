#include "MipQueuePolicy.h"

#include <cstdio>
#include <cstdlib>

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
	check(!shouldEvictOldestMipJob(0, 0, kMaxPendingMipBytes * 2), "never evict when queue is empty");
	check(!shouldEvictOldestMipJob(1, 1024, 1024), "small queue does not evict");
	check(!shouldEvictOldestMipJob(kMaxPendingMipJobs - 1, 1024, 1024), "just below job cap does not evict");
	check(shouldEvictOldestMipJob(kMaxPendingMipJobs, 1024, 1024), "at job cap evicts oldest");
	check(!shouldEvictOldestMipJob(4, kMaxPendingMipBytes - 4096, 4096), "at exact byte cap does not evict");
	check(shouldEvictOldestMipJob(4, kMaxPendingMipBytes - 4096, 4097), "exceeding byte cap evicts oldest");

	std::printf("PASS test-mip-queue-policy\n");
	return 0;
}
