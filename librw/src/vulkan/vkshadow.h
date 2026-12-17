#pragma once

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

namespace rw {
namespace vulkan {

struct SceneData;

// Directional sun shadow map (PCVR: 2- or 3-cascade 1024x1024 CSM D16_UNORM array,
// Android: 1-cascade 1024x1024 D16_UNORM array, hardware PCF comparison sampler).
// Zero 1-frame lag: beginFrame computes frame N's cascade matrices and clears
// casters; draws record frame N's opaque, skinned, alpha-cutout, and batched
// casters; endFrame records frame N's shadow command buffer and prepends it
// ahead of the main frame command buffer in vkQueueSubmit.
bool32 initSunShadowFallback(void);
void destroySunShadowResources(void);
void prewarmSunShadowPipelines(void);

VkImageView getSunShadowView(void);
VkSampler getSunShadowSampler(void);
float32 getSunShadowFrameRange(void);

// Prepares frame N's cascade light matrices in SceneData before the main scene
// pass opens, and resets frame N's caster list.
void prepareSunShadowSceneData(const float32 sunDirPlay[3],
                               const float32 focusPosPlay[3],
                               SceneData *scene);
// Re-derives frame N's cascade matrices when worldToPlay updates in beginUpdate()
// without clearing already-recorded casters.
void refreshSunShadowSceneData(const float32 sunDirPlay[3],
                               const float32 focusPosPlay[3],
                               SceneData *scene);

// Captures frame N's opaque WorldPos caster.
void recordSunShadowCaster(VkBuffer vbo, VkBuffer ibo, uint32 indexCount,
                           uint32 firstIndex, const float32 model[16],
                           bool32 largeBounds = 0);

// Captures frame N's skinned ped caster (SkinVertex + Set 2 dynamic bone UBO).
void recordSunShadowCasterSkinned(VkBuffer vbo, VkBuffer ibo, uint32 indexCount,
                                  uint32 firstIndex, const float32 model[16],
                                  uint32 boneDynamicOffset);

// Captures frame N's alpha-cutout tree/foliage/fence caster (WorldPos + WorldAttrib UV + diffuse texture).
void recordSunShadowCasterCutout(VkBuffer vbo, VkDeviceSize attribOffset,
                                 VkBuffer ibo, uint32 indexCount,
                                 uint32 firstIndex, const float32 model[16],
                                 VkDescriptorSet textureSet, float32 alphaRef);

// Captures frame N's static batched building caster (WorldArrayVertex / WorldArrayDualVertex).
void recordSunShadowCasterArray(VkBuffer vbo, VkBuffer ibo,
                                VkDeviceSize indexOffset, uint32 indexCount,
                                uint32 firstIndex, const float32 model[16],
                                bool32 isDual);

// Captures frame N's Im3D triangle mesh caster (e.g. tracked VR hands).
void recordSunShadowCasterIm3D(VkBuffer vbo, VkDeviceSize vboOffset,
                               VkBuffer ibo, VkDeviceSize iboOffset,
                               uint32 indexCount, const float32 model[16]);

void removeSunShadowCasterBuffer(VkBuffer buffer);

// Records frame N's complete multi-cascade shadow command buffer right before
// vkQueueSubmit so frame N's main pass reads frame N's own shadow map (0 lag).
// Returns 1 if cmd was recorded and should be submitted before frameCommands.
bool32 recordSunShadowCommandBuffer(VkCommandBuffer cmd);

} // namespace vulkan
} // namespace rw
#endif
