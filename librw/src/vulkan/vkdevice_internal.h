#pragma once

#include "rwvk.h"
#include "rwvkimpl.h"

#ifdef RW_VULKAN

namespace rw {
namespace vulkan {

// Shared Vulkan device/pass handles owned by vkdevice.cpp
extern VkRenderPass gScopeStorePass;
extern VkRenderPass gScopeLoadPass;
extern VkImageView gFullDensityFdmView;
extern uint64 gFrameSubmitSerial;
extern bool32 gFxaaIntegerStencilActive;

// Shared Vulkan helpers defined in vkdevice.cpp
VkShaderModule createPostFxModule(const uint32_t *code, size_t byteSize);
bool32 invertMatrix4(float32 out[16], const float32 input[16]);
void setIdentityMatrix(float32 matrix[16]);
void multiplyMatrix(float32 out[16], const float32 a[16], const float32 b[16]);

// SpaceWarp & XR_KHR_composition_layer_depth pass lifecycle (vkspacewarp.cpp)
bool32 prepareSpaceWarpForFrame(void);
bool32 isSpaceWarpFrameActive(void);
void recordSpaceWarpPass(FrameContext &frame);
void invalidateSpaceWarpHistory(void);
bool32 prepareDepthLayerForFrame(void);
void recordDepthLayerPass(FrameContext &frame);
void destroySpaceWarpResources(void);

// Offscreen auxiliary targets: wrist panels, scope, vehicle mirrors, PDA camera (vkauxiliary.cpp)
bool32 isScopeCaptureActive(void);
void beginAuxiliaryFrame(void);
void renderAuxiliaryPasses(void);
void markPdaCameraCullProjDirty(void);
void cancelPdaCameraCaptureInFlight(void);
void destroyAuxiliaryResources(void);

} // namespace vulkan
} // namespace rw

#endif // RW_VULKAN
