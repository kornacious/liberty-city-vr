#pragma once

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

namespace rw {
namespace vulkan {

// Lightweight Vulkan device-memory sub-allocator for device-local buffers and
// optimal-tiling texture images. Keeps separate slab pools per
// (memoryTypeIndex, resourceKind) so bufferImageGranularity is respected by
// construction, avoids desktop maxMemoryAllocationCount (4096) exhaustion, and
// reduces per-texture / per-VBO vkAllocateMemory driver stalls.
bool32 allocBindDeviceBufferMemory(VkBuffer buffer, VkMemoryPropertyFlags properties,
                                   VkMemoryPropertyFlags *actualPropertiesOut = nil);
bool32 allocBindDeviceImageMemory(VkImage image, VkMemoryPropertyFlags properties,
                                  VkDeviceSize *allocatedSizeOut = nil);

void releaseBufferMemory(VkBuffer buffer);
void releaseImageMemory(VkImage image);
void shutdownMemorySubAllocator(void);

} // namespace vulkan
} // namespace rw
#endif
