#pragma once

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

namespace rw {
namespace vulkan {

struct SceneData;

// Optional directional sun shadow map (2048x2048 PCVR / 1024x1024 Android,
// D16_UNORM with hardware PCF comparison sampler). Off by default.
bool32 initSunShadowFallback(void);
void destroySunShadowResources(void);

VkImageView getSunShadowView(void);
VkSampler getSunShadowSampler(void);

// Captures an opaque WorldVertex draw for the next frame's depth-only shadow pass.
void recordSunShadowCaster(VkBuffer vbo, VkBuffer ibo, uint32 indexCount,
                           uint32 firstIndex, const float32 model[16]);
void removeSunShadowCasterBuffer(VkBuffer buffer);

// Executes the depth-only shadow pass before the main scene pass opens and
// populates scene->sunShadowViewProj / scene->sunShadowParams.
void renderSunShadowPass(VkCommandBuffer cmd, const float32 sunDirPlay[3],
                         const float32 focusPosPlay[3], SceneData *scene);

} // namespace vulkan
} // namespace rw
#endif
