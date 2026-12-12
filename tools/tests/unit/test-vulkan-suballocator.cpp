#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "../../../librw/src/vulkan/vkmem_pool.h"

using rw::vulkan::SubAllocSlab;

int main()
{
	// 1. Basic aligned allocations and coalescing back to a single free span.
	{
		SubAllocSlab slab(1024);
		uint64_t a = 0, b = 0, c = 0;
		assert(slab.allocate(100, 16, a) && a == 0);
		assert(slab.allocate(100, 64, b) && b == 128);
		assert(slab.allocate(200, 256, c) && c == 256);
		assert(slab.usedBytes() == 400);
		assert(slab.allocationCount() == 3);

		// Free middle, then edges; must coalesce back into a single 1024-byte span.
		assert(slab.free(b, 100));
		assert(slab.free(a, 100));
		assert(slab.free(c, 200));
		assert(slab.empty());
		assert(slab.usedBytes() == 0);
		assert(slab.freeSpanCount() == 1);

		// Full capacity must be allocatable again.
		uint64_t full = 0;
		assert(slab.allocate(1024, 1, full) && full == 0);
		assert(slab.freeSpanCount() == 0);
		assert(slab.free(full, 1024));
		assert(slab.empty());
	}

	// 2. Non-power-of-two alignments (e.g., 48 / 192 bytes) and double-free rejection.
	{
		SubAllocSlab slab(4096);
		uint64_t p0 = 0, p1 = 0;
		assert(slab.allocate(37, 1, p0) && p0 == 0);
		assert(slab.allocate(128, 48, p1) && (p1 % 48) == 0 && p1 == 48);
		assert(slab.free(p1, 128));
		assert(!slab.free(p1, 128)); // double free rejected
		assert(slab.free(p0, 37));
		assert(slab.empty());
		assert(slab.freeSpanCount() == 1);
	}

	// 3. Stress fragmentation + reuse across 16 MiB slab (simulating texture streaming).
	{
		constexpr uint64_t kCap = 16ull * 1024ull * 1024ull;
		SubAllocSlab slab(kCap);
		struct Entry { uint64_t offset; uint64_t size; };
		std::vector<Entry> live;

		uint32_t rng = 0xC0FFEE12u;
		auto nextRand = [&]() -> uint32_t {
			rng = rng * 1664525u + 1013904223u;
			return rng;
		};

		for(int iter = 0; iter < 5000; ++iter){
			if(!live.empty() && (nextRand() % 3 == 0 || live.size() > 64)){
				const size_t idx = nextRand() % live.size();
				assert(slab.free(live[idx].offset, live[idx].size));
				live.erase(live.begin() + static_cast<ptrdiff_t>(idx));
			}else{
				const uint64_t sizes[] = { 4096, 16384, 32768, 65536, 131072, 262144 };
				const uint64_t aligns[] = { 256, 512, 4096, 65536 };
				const uint64_t sz = sizes[nextRand() % 6];
				const uint64_t al = aligns[nextRand() % 4];
				uint64_t off = 0;
				if(slab.allocate(sz, al, off)){
					assert((off % al) == 0);
					assert(off + sz <= kCap);
					// Verify no overlap with any live entry.
					for(const auto &e : live)
						assert(off + sz <= e.offset || e.offset + e.size <= off);
					live.push_back({ off, sz });
				}
			}
		}

		for(const auto &e : live)
			assert(slab.free(e.offset, e.size));
		assert(slab.empty());
		assert(slab.usedBytes() == 0);
		assert(slab.freeSpanCount() == 1);
	}

	std::puts("test-vulkan-suballocator: ok");
	return 0;
}
