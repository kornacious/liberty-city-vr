#include <mutex>
#include <unordered_map>
#include <vector>

#include "../rwbase.h"
#include "../rwerror.h"
#include "../rwplg.h"
#include "../rwrender.h"
#include "../rwpipeline.h"
#include "../rwobjects.h"
#include "../rwengine.h"
#include "rwvk.h"
#include "rwvkimpl.h"

#ifdef RW_VULKAN
#include "vkmem.h"
#include "vkmem_pool.h"

namespace rw {
namespace vulkan {
namespace {

constexpr VkDeviceSize kSlabSize = 16u * 1024u * 1024u;           // 16 MiB slabs
constexpr VkDeviceSize kMaxSubAllocSize = 4u * 1024u * 1024u;     // > 4 MiB -> dedicated

struct Slab {
	VkDeviceMemory memory = VK_NULL_HANDLE;
	SubAllocSlab allocator;
	explicit Slab(VkDeviceMemory mem, VkDeviceSize size)
		: memory(mem), allocator(static_cast<uint64_t>(size)) {}
};

struct PoolKey {
	uint32 memoryTypeIndex;
	bool isImage;
	bool operator==(const PoolKey &other) const noexcept {
		return memoryTypeIndex == other.memoryTypeIndex && isImage == other.isImage;
	}
};

struct PoolKeyHash {
	size_t operator()(const PoolKey &k) const noexcept {
		return (static_cast<size_t>(k.memoryTypeIndex) << 1) | (k.isImage ? 1u : 0u);
	}
};

struct TrackedAlloc {
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkDeviceSize offset = 0;
	VkDeviceSize size = 0;
	uint32 memoryTypeIndex = 0;
	bool isImage = false;
	bool dedicated = false;
};

std::mutex gMemMutex;
std::unordered_map<PoolKey, std::vector<Slab>, PoolKeyHash> gPools;
std::unordered_map<uint64_t, TrackedAlloc> gBufferAllocs;
std::unordered_map<uint64_t, TrackedAlloc> gImageAllocs;
uint32 gTotalSlabsCreated = 0;
uint32 gSubAllocCount = 0;
uint32 gDedicatedCount = 0;

template <typename HandleT>
uint64_t handleKey(HandleT h)
{
	return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(h));
}

bool allocateLocked(const VkMemoryRequirements &req, uint32 typeIndex, bool isImage,
                    TrackedAlloc &out)
{
	const VkDeviceSize align = req.alignment > 0 ? req.alignment : 1;
	if(req.size > kMaxSubAllocSize || req.size == 0){
		VkMemoryAllocateInfo allocInfo = {};
		allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		allocInfo.allocationSize = req.size;
		allocInfo.memoryTypeIndex = typeIndex;
		VkDeviceMemory mem = VK_NULL_HANDLE;
		if(vkAllocateMemory(gvk.device, &allocInfo, nil, &mem) != VK_SUCCESS)
			return false;
		out = { mem, 0, req.size, typeIndex, isImage, true };
		++gDedicatedCount;
		return true;
	}

	auto &slabs = gPools[{ typeIndex, isImage }];
	for(auto &slab : slabs){
		uint64_t offset = 0;
		if(slab.allocator.allocate(static_cast<uint64_t>(req.size),
		                           static_cast<uint64_t>(align), offset)){
			out = { slab.memory, static_cast<VkDeviceSize>(offset), req.size,
			        typeIndex, isImage, false };
			++gSubAllocCount;
			return true;
		}
	}

	// No existing slab had room — allocate a new 16 MiB slab.
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = kSlabSize;
	allocInfo.memoryTypeIndex = typeIndex;
	VkDeviceMemory slabMem = VK_NULL_HANDLE;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &slabMem) != VK_SUCCESS){
		// Fall back to exact-size dedicated allocation under memory pressure.
		allocInfo.allocationSize = req.size;
		if(vkAllocateMemory(gvk.device, &allocInfo, nil, &slabMem) != VK_SUCCESS)
			return false;
		out = { slabMem, 0, req.size, typeIndex, isImage, true };
		++gDedicatedCount;
		return true;
	}

	slabs.emplace_back(slabMem, kSlabSize);
	++gTotalSlabsCreated;
	uint64_t offset = 0;
	if(!slabs.back().allocator.allocate(static_cast<uint64_t>(req.size),
	                                    static_cast<uint64_t>(align), offset)){
		vkFreeMemory(gvk.device, slabMem, nil);
		slabs.pop_back();
		return false;
	}
	out = { slabMem, static_cast<VkDeviceSize>(offset), req.size,
	        typeIndex, isImage, false };
	++gSubAllocCount;
	return true;
}

void releaseLocked(const TrackedAlloc &alloc)
{
	if(alloc.memory == VK_NULL_HANDLE || gvk.device == VK_NULL_HANDLE)
		return;
	if(alloc.dedicated){
		vkFreeMemory(gvk.device, alloc.memory, nil);
		return;
	}
	auto poolIt = gPools.find({ alloc.memoryTypeIndex, alloc.isImage });
	if(poolIt == gPools.end())
		return;
	auto &slabs = poolIt->second;
	for(size_t i = 0; i < slabs.size(); ++i){
		if(slabs[i].memory != alloc.memory)
			continue;
		slabs[i].allocator.free(static_cast<uint64_t>(alloc.offset),
		                        static_cast<uint64_t>(alloc.size));
		// Release completely empty slabs when at least one other slab remains
		// in the pool (keeps one warm slab per pool to avoid thrashing).
		if(slabs[i].allocator.empty() && slabs.size() > 1){
			vkFreeMemory(gvk.device, slabs[i].memory, nil);
			slabs.erase(slabs.begin() + static_cast<ptrdiff_t>(i));
		}
		return;
	}
}

} // namespace

bool32
allocBindDeviceBufferMemory(VkBuffer buffer, VkMemoryPropertyFlags properties,
                            VkMemoryPropertyFlags *actualPropertiesOut)
{
	if(buffer == VK_NULL_HANDLE || gvk.device == VK_NULL_HANDLE)
		return 0;
	VkMemoryRequirements req;
	vkGetBufferMemoryRequirements(gvk.device, buffer, &req);
	uint32 typeIndex = 0;
	if(!findMemoryType(req.memoryTypeBits, properties, &typeIndex))
		return 0;

	TrackedAlloc alloc;
	{
		std::lock_guard<std::mutex> lock(gMemMutex);
		if(!allocateLocked(req, typeIndex, false, alloc))
			return 0;
		if(vkBindBufferMemory(gvk.device, buffer, alloc.memory, alloc.offset) != VK_SUCCESS){
			releaseLocked(alloc);
			return 0;
		}
		gBufferAllocs[handleKey(buffer)] = alloc;
	}
	if(actualPropertiesOut)
		*actualPropertiesOut = gvk.memoryProperties.memoryTypes[typeIndex].propertyFlags;
	return 1;
}

bool32
allocBindDeviceImageMemory(VkImage image, VkMemoryPropertyFlags properties,
                           VkDeviceSize *allocatedSizeOut)
{
	if(image == VK_NULL_HANDLE || gvk.device == VK_NULL_HANDLE)
		return 0;
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(gvk.device, image, &req);
	uint32 typeIndex = 0;
	if(!findMemoryType(req.memoryTypeBits, properties, &typeIndex))
		return 0;

	TrackedAlloc alloc;
	{
		std::lock_guard<std::mutex> lock(gMemMutex);
		if(!allocateLocked(req, typeIndex, true, alloc))
			return 0;
		if(vkBindImageMemory(gvk.device, image, alloc.memory, alloc.offset) != VK_SUCCESS){
			releaseLocked(alloc);
			return 0;
		}
		gImageAllocs[handleKey(image)] = alloc;
	}
	if(allocatedSizeOut)
		*allocatedSizeOut = req.size;
	return 1;
}

void
releaseBufferMemory(VkBuffer buffer)
{
	if(buffer == VK_NULL_HANDLE)
		return;
	std::lock_guard<std::mutex> lock(gMemMutex);
	auto it = gBufferAllocs.find(handleKey(buffer));
	if(it == gBufferAllocs.end())
		return;
	const TrackedAlloc alloc = it->second;
	gBufferAllocs.erase(it);
	releaseLocked(alloc);
}

void
releaseImageMemory(VkImage image)
{
	if(image == VK_NULL_HANDLE)
		return;
	std::lock_guard<std::mutex> lock(gMemMutex);
	auto it = gImageAllocs.find(handleKey(image));
	if(it == gImageAllocs.end())
		return;
	const TrackedAlloc alloc = it->second;
	gImageAllocs.erase(it);
	releaseLocked(alloc);
}

void
shutdownMemorySubAllocator(void)
{
	std::lock_guard<std::mutex> lock(gMemMutex);
	if(gvk.device != VK_NULL_HANDLE){
		for(const auto &kv : gBufferAllocs)
			if(kv.second.dedicated && kv.second.memory != VK_NULL_HANDLE)
				vkFreeMemory(gvk.device, kv.second.memory, nil);
		for(const auto &kv : gImageAllocs)
			if(kv.second.dedicated && kv.second.memory != VK_NULL_HANDLE)
				vkFreeMemory(gvk.device, kv.second.memory, nil);
		for(auto &kv : gPools){
			for(auto &slab : kv.second)
				if(slab.memory != VK_NULL_HANDLE)
					vkFreeMemory(gvk.device, slab.memory, nil);
		}
	}
	gBufferAllocs.clear();
	gImageAllocs.clear();
	gPools.clear();
	gTotalSlabsCreated = 0;
	gSubAllocCount = 0;
	gDedicatedCount = 0;
}

} // namespace vulkan
} // namespace rw
#endif
