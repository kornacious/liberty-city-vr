#include <math.h>
#include <string.h>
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
#include "VulkanPlatform.h"
#include "vkshadow.h"

static const uint32_t kShadowVertSpv[] =
#include "rw_shadow_vert.h"
;

namespace rw {
namespace vulkan {
namespace {

constexpr uint32 kShadowMapSize =
#if defined(__ANDROID__)
	1024u;
#else
	2048u;
#endif
constexpr float32 kShadowHalfExtent = 48.0f;
constexpr float32 kShadowDepthHalf = 110.0f;
constexpr size_t kMaxShadowCasters = 768u;

struct ShadowCaster {
	VkBuffer vbo;
	VkBuffer ibo;
	uint32 indexCount;
	uint32 firstIndex;
	float32 model[16];
};

struct ShadowState {
	// 1x1 D16_UNORM fallback depth image (cleared to 1.0) so Set 3 binding 3
	// always binds a valid depth image view for sampler2DShadow even when OFF.
	VkImage fallbackImage = VK_NULL_HANDLE;
	VkDeviceMemory fallbackMemory = VK_NULL_HANDLE;
	VkImageView fallbackView = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;

	// Full-resolution shadow map resources (allocated lazily when enabled).
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkImageView view = VK_NULL_HANDLE;
	VkRenderPass renderPass = VK_NULL_HANDLE;
	VkFramebuffer framebuffer = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	VkPipeline pipeline = VK_NULL_HANDLE;
	bool32 ready = 0;
	bool32 failed = 0;
	bool32 hasRenderedFrame = 0;
};

ShadowState gShadow;
std::vector<ShadowCaster> gShadowCasters;

void
matMul4(float32 out[16], const float32 a[16], const float32 b[16])
{
	for(int col = 0; col < 4; col++){
		for(int row = 0; row < 4; row++){
			out[col*4 + row] =
				a[0*4 + row]*b[col*4 + 0] +
				a[1*4 + row]*b[col*4 + 1] +
				a[2*4 + row]*b[col*4 + 2] +
				a[3*4 + row]*b[col*4 + 3];
		}
	}
}

bool
buildSunShadowViewProj(float32 outVp[16], const float32 sunDirPlay[3],
                       const float32 focusPlay[3])
{
	const float32 sx = sunDirPlay[0], sy = sunDirPlay[1], sz = sunDirPlay[2];
	const float32 sLenSq = sx*sx + sy*sy + sz*sz;
	if(sLenSq < 1e-4f)
		return false;
	const float32 invLen = 1.0f / sqrtf(sLenSq);
	// Light looks from sun toward origin: forward = -sunDir.
	const float32 lx = sx * invLen;
	const float32 ly = sy * invLen;
	const float32 lz = sz * invLen;
	if(ly < 0.08f)
		return false; // sun below or right on horizon

	// Choose a stable up reference not parallel to sun direction.
	float32 refX = 0.0f, refY = 1.0f, refZ = 0.0f;
	if(fabsf(ly) > 0.96f){
		refX = 0.0f; refY = 0.0f; refZ = 1.0f;
	}
	// right = normalize(cross(ref, L))
	float32 rx = refY*lz - refZ*ly;
	float32 ry = refZ*lx - refX*lz;
	float32 rz = refX*ly - refY*lx;
	const float32 rLen = sqrtf(rx*rx + ry*ry + rz*rz);
	if(rLen < 1e-5f) return false;
	rx /= rLen; ry /= rLen; rz /= rLen;

	// up = cross(L, right)
	const float32 ux = ly*rz - lz*ry;
	const float32 uy = lz*rx - lx*rz;
	const float32 uz = lx*ry - ly*rx;

	// Project focus onto light basis and snap to shadow texel grid to prevent
	// shadow swimming during head/camera translation.
	float32 cx = rx*focusPlay[0] + ry*focusPlay[1] + rz*focusPlay[2];
	float32 cy = ux*focusPlay[0] + uy*focusPlay[1] + uz*focusPlay[2];
	const float32 cz = lx*focusPlay[0] + ly*focusPlay[1] + lz*focusPlay[2];
	const float32 texelWorld = (2.0f * kShadowHalfExtent) / (float32)kShadowMapSize;
	cx = floorf(cx / texelWorld) * texelWorld;
	cy = floorf(cy / texelWorld) * texelWorld;

	// Column-major orthographic light view-projection mapping:
	//   X in [cx - H, cx + H] -> [-1, +1]
	//   Y in [cy - H, cy + H] -> [-1, +1] (Vulkan clip Y down handled identically in shader)
	//   Z along -L in [cz + D, cz - D] -> [0, 1] (near at +D toward sun, far at -D away)
	const float32 invH = 1.0f / kShadowHalfExtent;
	const float32 inv2D = 1.0f / (2.0f * kShadowDepthHalf);

	memset(outVp, 0, sizeof(float32) * 16);
	outVp[0]  = rx * invH;
	outVp[4]  = ry * invH;
	outVp[8]  = rz * invH;
	outVp[12] = -cx * invH;

	outVp[1]  = ux * invH;
	outVp[5]  = uy * invH;
	outVp[9]  = uz * invH;
	outVp[13] = -cy * invH;

	// z = ((cz + D) - dot(L, P)) / (2*D) -> 0 at sun-side near plane, 1 at far plane.
	outVp[2]  = -lx * inv2D;
	outVp[6]  = -ly * inv2D;
	outVp[10] = -lz * inv2D;
	outVp[14] = (cz + kShadowDepthHalf) * inv2D;

	outVp[15] = 1.0f;
	return true;
}

bool32
ensureFullShadowResources(void)
{
	if(gShadow.ready)
		return 1;
	if(gShadow.failed || gvk.device == VK_NULL_HANDLE || gShadow.sampler == VK_NULL_HANDLE)
		return 0;

	VkImageCreateInfo imgInfo = {};
	imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imgInfo.imageType = VK_IMAGE_TYPE_2D;
	imgInfo.format = VK_FORMAT_D16_UNORM;
	imgInfo.extent = { kShadowMapSize, kShadowMapSize, 1 };
	imgInfo.mipLevels = 1;
	imgInfo.arrayLayers = 1;
	imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imgInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
	                VK_IMAGE_USAGE_SAMPLED_BIT;
	imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imgInfo, nil, &gShadow.image) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(gvk.device, gShadow.image, &req);
	uint32 memType = 0;
	if(!findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &memType)){
		gShadow.failed = 1;
		return 0;
	}
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = req.size;
	allocInfo.memoryTypeIndex = memType;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gShadow.memory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gShadow.image, gShadow.memory, 0) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}
	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = gShadow.image;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = VK_FORMAT_D16_UNORM;
	viewInfo.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
	if(vkCreateImageView(gvk.device, &viewInfo, nil, &gShadow.view) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}

	VkAttachmentDescription depthAtt = {};
	depthAtt.format = VK_FORMAT_D16_UNORM;
	depthAtt.samples = VK_SAMPLE_COUNT_1_BIT;
	depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	depthAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	depthAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	depthAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	depthAtt.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

	VkAttachmentReference depthRef = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
	VkSubpassDescription subpass = {};
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.pDepthStencilAttachment = &depthRef;

	VkSubpassDependency dep = {};
	dep.srcSubpass = 0;
	dep.dstSubpass = VK_SUBPASS_EXTERNAL;
	dep.srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	dep.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

	VkRenderPassCreateInfo rpInfo = {};
	rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rpInfo.attachmentCount = 1;
	rpInfo.pAttachments = &depthAtt;
	rpInfo.subpassCount = 1;
	rpInfo.pSubpasses = &subpass;
	rpInfo.dependencyCount = 1;
	rpInfo.pDependencies = &dep;
	if(vkCreateRenderPass(gvk.device, &rpInfo, nil, &gShadow.renderPass) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}

	VkFramebufferCreateInfo fbInfo = {};
	fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	fbInfo.renderPass = gShadow.renderPass;
	fbInfo.attachmentCount = 1;
	fbInfo.pAttachments = &gShadow.view;
	fbInfo.width = kShadowMapSize;
	fbInfo.height = kShadowMapSize;
	fbInfo.layers = 1;
	if(vkCreateFramebuffer(gvk.device, &fbInfo, nil, &gShadow.framebuffer) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}

	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(float32) * 16;
	VkPipelineLayoutCreateInfo plInfo = {};
	plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	plInfo.pushConstantRangeCount = 1;
	plInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gShadow.pipelineLayout) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}

	VkShaderModuleCreateInfo modInfo = {};
	modInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	modInfo.codeSize = sizeof(kShadowVertSpv);
	modInfo.pCode = kShadowVertSpv;
	VkShaderModule vertModule = VK_NULL_HANDLE;
	if(vkCreateShaderModule(gvk.device, &modInfo, nil, &vertModule) != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}

	VkPipelineShaderStageCreateInfo stage = {};
	stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
	stage.module = vertModule;
	stage.pName = "main";

	VkVertexInputBindingDescription binding = { 0, sizeof(WorldVertex), VK_VERTEX_INPUT_RATE_VERTEX };
	VkVertexInputAttributeDescription posAttr = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(WorldVertex, position) };
	VkPipelineVertexInputStateCreateInfo vi = {};
	vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	vi.vertexBindingDescriptionCount = 1;
	vi.pVertexBindingDescriptions = &binding;
	vi.vertexAttributeDescriptionCount = 1;
	vi.pVertexAttributeDescriptions = &posAttr;

	VkPipelineInputAssemblyStateCreateInfo ia = {};
	ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

	VkPipelineViewportStateCreateInfo vp = {};
	vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	vp.viewportCount = 1;
	vp.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rs = {};
	rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_BACK_BIT;
	rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rs.depthBiasEnable = VK_TRUE;
	rs.depthBiasConstantFactor = 1.75f;
	rs.depthBiasSlopeFactor = 2.25f;
	rs.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo ms = {};
	ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineDepthStencilStateCreateInfo ds = {};
	ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	ds.depthTestEnable = VK_TRUE;
	ds.depthWriteEnable = VK_TRUE;
	ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

	const VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dyn = {};
	dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dyn.dynamicStateCount = 2;
	dyn.pDynamicStates = dynStates;

	VkGraphicsPipelineCreateInfo gpInfo = {};
	gpInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	gpInfo.stageCount = 1;
	gpInfo.pStages = &stage;
	gpInfo.pVertexInputState = &vi;
	gpInfo.pInputAssemblyState = &ia;
	gpInfo.pViewportState = &vp;
	gpInfo.pRasterizationState = &rs;
	gpInfo.pMultisampleState = &ms;
	gpInfo.pDepthStencilState = &ds;
	gpInfo.pDynamicState = &dyn;
	gpInfo.layout = gShadow.pipelineLayout;
	gpInfo.renderPass = gShadow.renderPass;

	const VkResult res = vkCreateGraphicsPipelines(
		gvk.device, getPipelineCache(), 1, &gpInfo, nil, &gShadow.pipeline);
	vkDestroyShaderModule(gvk.device, vertModule, nil);
	if(res != VK_SUCCESS){
		gShadow.failed = 1;
		return 0;
	}
	gShadow.ready = 1;
	VKLOG("directional sun shadow map ready (%ux%u D16 PCF)", kShadowMapSize, kShadowMapSize);
	return 1;
}

} // namespace

bool32
initSunShadowFallback(void)
{
	if(gShadow.fallbackView != VK_NULL_HANDLE && gShadow.sampler != VK_NULL_HANDLE)
		return 1;
	if(gvk.device == VK_NULL_HANDLE)
		return 0;

	VkImageCreateInfo imgInfo = {};
	imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imgInfo.imageType = VK_IMAGE_TYPE_2D;
	imgInfo.format = VK_FORMAT_D16_UNORM;
	imgInfo.extent = { 1, 1, 1 };
	imgInfo.mipLevels = 1;
	imgInfo.arrayLayers = 1;
	imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
	                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
	                VK_IMAGE_USAGE_SAMPLED_BIT;
	imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imgInfo, nil, &gShadow.fallbackImage) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(gvk.device, gShadow.fallbackImage, &req);
	uint32 memType = 0;
	if(!findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &memType))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = req.size;
	allocInfo.memoryTypeIndex = memType;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gShadow.fallbackMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gShadow.fallbackImage, gShadow.fallbackMemory, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = gShadow.fallbackImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = VK_FORMAT_D16_UNORM;
	viewInfo.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
	if(vkCreateImageView(gvk.device, &viewInfo, nil, &gShadow.fallbackView) != VK_SUCCESS)
		return 0;

	VkSamplerCreateInfo sampInfo = {};
	sampInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	sampInfo.magFilter = VK_FILTER_LINEAR;
	sampInfo.minFilter = VK_FILTER_LINEAR;
	sampInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	sampInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	sampInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	sampInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	sampInfo.compareEnable = VK_TRUE;
	sampInfo.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
	sampInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
	if(vkCreateSampler(gvk.device, &sampInfo, nil, &gShadow.sampler) != VK_SUCCESS)
		return 0;

	// Transition 1x1 fallback depth image to DEPTH_STENCIL_READ_ONLY_OPTIMAL
	// with depth cleared to 1.0 (fully lit).
	VkCommandBuffer cmd = beginOneShot();
	if(cmd != VK_NULL_HANDLE){
		VkImageMemoryBarrier toTransfer = {};
		toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		toTransfer.srcQueueFamilyIndex = toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toTransfer.image = gShadow.fallbackImage;
		toTransfer.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
		                     VK_PIPELINE_STAGE_TRANSFER_BIT,
		                     0, 0, nil, 0, nil, 1, &toTransfer);
		VkClearDepthStencilValue clearVal = { 1.0f, 0 };
		VkImageSubresourceRange range = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
		vkCmdClearDepthStencilImage(cmd, gShadow.fallbackImage,
		                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		                            &clearVal, 1, &range);
		VkImageMemoryBarrier toRead = toTransfer;
		toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		toRead.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
		                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		                     0, 0, nil, 0, nil, 1, &toRead);
		endOneShot(cmd);
	}
	return 1;
}

void
destroySunShadowResources(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		if(gShadow.pipeline) vkDestroyPipeline(gvk.device, gShadow.pipeline, nil);
		if(gShadow.pipelineLayout) vkDestroyPipelineLayout(gvk.device, gShadow.pipelineLayout, nil);
		if(gShadow.framebuffer) vkDestroyFramebuffer(gvk.device, gShadow.framebuffer, nil);
		if(gShadow.renderPass) vkDestroyRenderPass(gvk.device, gShadow.renderPass, nil);
		if(gShadow.view) vkDestroyImageView(gvk.device, gShadow.view, nil);
		if(gShadow.image) vkDestroyImage(gvk.device, gShadow.image, nil);
		if(gShadow.memory) vkFreeMemory(gvk.device, gShadow.memory, nil);
		if(gShadow.sampler) vkDestroySampler(gvk.device, gShadow.sampler, nil);
		if(gShadow.fallbackView) vkDestroyImageView(gvk.device, gShadow.fallbackView, nil);
		if(gShadow.fallbackImage) vkDestroyImage(gvk.device, gShadow.fallbackImage, nil);
		if(gShadow.fallbackMemory) vkFreeMemory(gvk.device, gShadow.fallbackMemory, nil);
	}
	gShadow = {};
	gShadowCasters.clear();
}

VkImageView
getSunShadowView(void)
{
	if(gvk.sunShadowsEnabled && gShadow.ready && gShadow.hasRenderedFrame &&
	   gShadow.view != VK_NULL_HANDLE)
		return gShadow.view;
	return gShadow.fallbackView;
}

VkSampler
getSunShadowSampler(void)
{
	return gShadow.sampler;
}

void
recordSunShadowCaster(VkBuffer vbo, VkBuffer ibo, uint32 indexCount,
                      uint32 firstIndex, const float32 model[16])
{
	if(!gvk.sunShadowsEnabled || !gvk.firstPersonActive || gvk.wristPanelOffscreen ||
	   vbo == VK_NULL_HANDLE || ibo == VK_NULL_HANDLE || indexCount == 0 ||
	   gShadowCasters.size() >= kMaxShadowCasters)
		return;
	// Only capture casters within 56m of the viewer in play space.
	const float32 dx = model[12] - gvk.headPosition[0];
	const float32 dy = model[13] - gvk.headPosition[1];
	const float32 dz = model[14] - gvk.headPosition[2];
	if(dx*dx + dy*dy + dz*dz > 56.0f * 56.0f)
		return;
	ShadowCaster c;
	c.vbo = vbo;
	c.ibo = ibo;
	c.indexCount = indexCount;
	c.firstIndex = firstIndex;
	memcpy(c.model, model, sizeof(c.model));
	gShadowCasters.push_back(c);
}

void
removeSunShadowCasterBuffer(VkBuffer buffer)
{
	if(buffer == VK_NULL_HANDLE || gShadowCasters.empty())
		return;
	size_t writeIdx = 0;
	for(size_t i = 0; i < gShadowCasters.size(); ++i){
		if(gShadowCasters[i].vbo == buffer || gShadowCasters[i].ibo == buffer)
			continue;
		if(writeIdx != i)
			gShadowCasters[writeIdx] = gShadowCasters[i];
		++writeIdx;
	}
	gShadowCasters.resize(writeIdx);
}

void
renderSunShadowPass(VkCommandBuffer cmd, const float32 sunDirPlay[3],
                    const float32 focusPosPlay[3], SceneData *scene)
{
	if(!scene)
		return;
	memset(scene->sunShadowParams, 0, sizeof(scene->sunShadowParams));
	if(!gvk.sunShadowsEnabled || !gvk.firstPersonActive){
		gShadowCasters.clear();
		return;
	}
	if(!ensureFullShadowResources())
		return;

	float32 lightVp[16];
	if(gShadowCasters.empty() || !buildSunShadowViewProj(lightVp, sunDirPlay, focusPosPlay)){
		gShadowCasters.clear();
		return;
	}

	VkClearValue clearDepth = {};
	clearDepth.depthStencil.depth = 1.0f;
	VkRenderPassBeginInfo rpInfo = {};
	rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	rpInfo.renderPass = gShadow.renderPass;
	rpInfo.framebuffer = gShadow.framebuffer;
	rpInfo.renderArea.extent = { kShadowMapSize, kShadowMapSize };
	rpInfo.clearValueCount = 1;
	rpInfo.pClearValues = &clearDepth;
	vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

	VkViewport vp = {};
	vp.width = (float32)kShadowMapSize;
	vp.height = (float32)kShadowMapSize;
	vp.maxDepth = 1.0f;
	VkRect2D sc = {};
	sc.extent = { kShadowMapSize, kShadowMapSize };
	vkCmdSetViewport(cmd, 0, 1, &vp);
	vkCmdSetScissor(cmd, 0, 1, &sc);
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gShadow.pipeline);

	VkBuffer lastVbo = VK_NULL_HANDLE;
	VkBuffer lastIbo = VK_NULL_HANDLE;
	const VkDeviceSize zeroOffset = 0;
	for(const ShadowCaster &c : gShadowCasters){
		if(c.vbo != lastVbo){
			vkCmdBindVertexBuffers(cmd, 0, 1, &c.vbo, &zeroOffset);
			lastVbo = c.vbo;
		}
		if(c.ibo != lastIbo){
			vkCmdBindIndexBuffer(cmd, c.ibo, 0, VK_INDEX_TYPE_UINT16);
			lastIbo = c.ibo;
		}
		float32 mvp[16];
		matMul4(mvp, lightVp, c.model);
		vkCmdPushConstants(cmd, gShadow.pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT,
		                   0, sizeof(mvp), mvp);
		vkCmdDrawIndexed(cmd, c.indexCount, 1, c.firstIndex, 0, 0);
	}
	vkCmdEndRenderPass(cmd);
	gShadowCasters.clear();
	gShadow.hasRenderedFrame = 1;

	memcpy(scene->sunShadowViewProj, lightVp, sizeof(lightVp));
	scene->sunShadowParams[0] = 1.0f;
	scene->sunShadowParams[1] = 1.0f / (float32)kShadowMapSize;
	scene->sunShadowParams[2] = kShadowHalfExtent - 4.0f;
	scene->sunShadowParams[3] = 0.0015f;
}

} // namespace vulkan
} // namespace rw
#endif
