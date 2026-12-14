#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "../../../librw/src/vulkan/vkbindless_slots.h"

using rw::vulkan::BindlessSlotAllocator;

int main()
{
	// 1. Slot 0 is reserved for fallback; deduplication works per (owner, samplerKey).
	{
		BindlessSlotAllocator table(8);
		bool isNew = false;
		assert(table.acquire(0, 0, isNew) == 0 && !isNew);

		const uint32_t s1 = table.acquire(100, 1, isNew);
		assert(s1 == 1 && isNew);
		const uint32_t s1Again = table.acquire(100, 1, isNew);
		assert(s1Again == 1 && !isNew);

		const uint32_t s2 = table.acquire(100, 2, isNew);
		assert(s2 == 2 && isNew);
		assert(table.activeCount() == 2);

		// Detaching owner removes lookup immediately but does not recycle until fence.
		std::vector<uint32_t> retired;
		table.detachOwner(100, retired);
		assert(retired.size() == 2);
		assert(table.activeCount() == 0);
		assert(table.freeListCount() == 0);

		const uint32_t s3 = table.acquire(200, 1, isNew);
		assert(s3 == 3 && isNew);

		// Recycling retired slots makes them reusable.
		table.recycle(retired);
		assert(table.freeListCount() == 2);
		const uint32_t s4 = table.acquire(201, 1, isNew);
		assert((s4 == 1 || s4 == 2) && isNew);
	}

	// 2. Cap enforcement falls back cleanly to slot 0 without crashing.
	{
		BindlessSlotAllocator table(4); // slots 1, 2, 3 available
		bool isNew = false;
		assert(table.acquire(1, 0, isNew) == 1 && isNew);
		assert(table.acquire(2, 0, isNew) == 2 && isNew);
		assert(table.acquire(3, 0, isNew) == 3 && isNew);
		assert(table.acquire(4, 0, isNew) == 0 && !isNew);

		std::vector<uint32_t> retired;
		table.detachOwner(2, retired);
		table.recycle(retired);
		assert(table.acquire(4, 0, isNew) == 2 && isNew);
	}

	// 3. Default bindless MDI policy: enabled on desktop discrete/integrated GPUs,
	//    disabled on Android, Qualcomm Adreno (0x5143), and CPU software rasterizers.
	{
		using rw::vulkan::shouldDefaultEnableBindlessWorld;
		assert(shouldDefaultEnableBindlessWorld(0x10DEu, 2u, false));  // Desktop NVIDIA discrete
		assert(shouldDefaultEnableBindlessWorld(0x1002u, 2u, false));  // Desktop AMD discrete
		assert(shouldDefaultEnableBindlessWorld(0x8086u, 1u, false));  // Desktop Intel integrated
		assert(!shouldDefaultEnableBindlessWorld(0x5143u, 1u, false)); // Qualcomm Adreno
		assert(!shouldDefaultEnableBindlessWorld(0x10DEu, 2u, true));  // Android always off
		assert(!shouldDefaultEnableBindlessWorld(0x10005u, 4u, false)); // Lavapipe CPU
	}

	std::puts("test-bindless-table: ok");
	return 0;
}
