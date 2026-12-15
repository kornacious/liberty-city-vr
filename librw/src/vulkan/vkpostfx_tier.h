#pragma once

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

namespace rw {
namespace vulkan {

// PCVR Visual Tier post-processing subsystems:
//  1. 5-mip Dual-Filter Kawase HDR Bloom Pyramid (when HDR bloom is active on PCVR)
//  2. Half-res R32_SFLOAT depth resolve (1x or MSAA) powering both GTAO & depth-raymarched SSR
//  3. Lightweight half-res Horizon-Based GTAO + depth-aware bilateral blur
bool32 initPostFxTier(void);
void destroyPostFxTier(void);
void resetPostFxTierFrameState(void);
// Pre-allocates PCVR Visual Tier render passes, pipelines, images, and updates
// per-frame descriptor sets outside command buffer recording (called from beginFrame).
void preparePostFxTierForFrame(uint32 frameIndex,
                               bool32 needHalfDepth,
                               bool32 needGtao,
                               bool32 needBloom,
                               VkImageView sceneDepthView,
                               VkImageView sceneColourView);

VkImageView getBloomFallbackView(void);
VkImageView getGtaoFallbackView(void);
VkImageView getEnvDepthFallbackView(void);

// Returns the previous frame's half-res resolved depth view (for Set 3 binding 4 SSR),
// or fallback view when unavailable.
VkImageView getPreviousHalfDepthView(uint32 prevFrameIndex, bool32 *validOut);

// Runs half-res depth resolve (for GTAO and/or PCVR depth-raymarched SSR).
bool32 recordHalfDepthResolve(VkCommandBuffer cmd, uint32 frameIndex,
                              VkImageView sceneDepthView, bool32 isMsaa,
                              uint32 srcWidth, uint32 srcHeight);

// Runs half-res GTAO + bilateral blur into gtaoBlurView.
bool32 recordGtaoPasses(VkCommandBuffer cmd, uint32 frameIndex,
                        const float32 eyeTanLrtb[2][4]);

// Runs 5-mip Dual-Filter Kawase downsample + additive tent upsample HDR bloom pyramid.
bool32 recordBloomPyramid(VkCommandBuffer cmd, uint32 frameIndex,
                          VkImageView sceneColourView,
                          uint32 srcWidth, uint32 srcHeight);

VkImageView getActiveBloomView(void);
VkImageView getActiveGtaoView(void);

} // namespace vulkan
} // namespace rw
#endif
