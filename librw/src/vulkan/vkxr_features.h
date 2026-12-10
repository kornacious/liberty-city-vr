#pragma once

#include "rwvk.h"
#include "rwvkimpl.h"

#ifdef RW_VULKAN

namespace rw {
namespace vulkan {

// PCVR Variable Rate Shading (VK_KHR_fragment_shading_rate)
bool32 initVrsResources(void);
void updateVrsImageIfDirty(VkCommandBuffer cmd);
void shutdownVrsResources(void);

// OpenXR Hidden-Area Visibility Mask (XR_KHR_visibility_mask)
bool32 initVisibilityMaskPipeline(void);
void prepareVisibilityMaskForFrame(void);
void drawVisibilityMask(VkCommandBuffer cmd);
void shutdownVisibilityMaskResources(void);

} // namespace vulkan
} // namespace rw

#endif // RW_VULKAN
