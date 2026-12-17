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
#include "SunShadowCsm.h"
#include "VertexPack.h"
#include "vkshadow.h"

static const uint32_t kShadowVertSpv[] =
#include "rw_shadow_vert.h"
;
static const uint32_t kShadowSkinVertSpv[] =
#include "rw_shadow_skin_vert.h"
;
static const uint32_t kShadowCutoutVertSpv[] =
#include "rw_shadow_cutout_vert.h"
;
static const uint32_t kShadowCutoutFragSpv[] =
#include "rw_shadow_cutout_frag.h"
;

namespace rw {
namespace vulkan {
namespace {

inline SunShadowCsm::CascadeConfig activeCascadeConfig(bool buildingShadows)
{
#if defined(__ANDROID__)
	(void)buildingShadows;
	return SunShadowCsm::MobileConfig();
#else
	return SunShadowCsm::DesktopConfig(buildingShadows);
#endif
}

inline SunShadowCsm::CascadeConfig maxCascadeConfig(void)
{
#if defined(__ANDROID__)
	return SunShadowCsm::MobileConfig();
#else
	return SunShadowCsm::DesktopConfig(true);
#endif
}

constexpr size_t kMaxShadowCasters =
#if defined(__ANDROID__)
	768u;
#else
	4096u;
#endif

enum ShadowCasterKind : uint8 {
	CASTER_OPAQUE = 0,
	CASTER_SKINNED = 1,
	CASTER_CUTOUT = 2,
	CASTER_ARRAY = 3,
	CASTER_ARRAY_DUAL = 4,
	CASTER_IM3D = 5,
};

struct ShadowCaster {
	VkBuffer vbo;
	VkDeviceSize vboOffset;
	VkDeviceSize attribOffset;
	VkBuffer ibo;
	VkDeviceSize iboOffset;
	uint32 indexCount;
	uint32 firstIndex;
	uint32 boneOffset;
	VkDescriptorSet textureSet;
	float32 alphaRef;
	ShadowCasterKind kind;
	float32 distSq;
	float32 model[16];
};

struct ShadowCutoutPush {
	float32 lightMvp[16];
	float32 alphaParams[4];
};

struct ShadowState {
	// 1x1 D16_UNORM 2D-array fallback depth image (cleared to 1.0) so Set 3 binding 3
	// always binds a valid depth image view for sampler2DArrayShadow even when OFF.
	VkImage fallbackImage = VK_NULL_HANDLE;
	VkDeviceMemory fallbackMemory = VK_NULL_HANDLE;
	VkImageView fallbackView = VK_NULL_HANDLE;
	VkSampler sampler = VK_NULL_HANDLE;

	// Full-resolution shadow map array (1 layer Android, 3 layers PCVR CSM).
	SunShadowCsm::CascadeConfig cfg;
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkImageView arrayView = VK_NULL_HANDLE;
	VkImageView layerViews[SunShadowCsm::kMaxCascades] = {};
	VkRenderPass renderPass = VK_NULL_HANDLE;
	VkFramebuffer framebuffers[SunShadowCsm::kMaxCascades] = {};

	VkPipelineLayout opaqueLayout = VK_NULL_HANDLE;
	VkPipelineLayout skinLayout = VK_NULL_HANDLE;
	VkPipelineLayout cutoutLayout = VK_NULL_HANDLE;

	VkPipeline pipelineOpaque = VK_NULL_HANDLE;
	VkPipeline pipelineSkin = VK_NULL_HANDLE;
	VkPipeline pipelineCutout = VK_NULL_HANDLE;
	VkPipeline pipelineArray = VK_NULL_HANDLE;
	VkPipeline pipelineArrayDual = VK_NULL_HANDLE;
	VkPipeline pipelineIm3D = VK_NULL_HANDLE;

	bool32 ready = 0;
	bool32 failed = 0;
	bool32 frameActive = 0;
	float32 frameRange = 0.0f;
	float32 frameLightVp[SunShadowCsm::kMaxCascades][16] = {};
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

bool32
ensureFullShadowResources(void)
{
	if(gShadow.ready)
		return 1;
	if(gShadow.failed || gvk.device == VK_NULL_HANDLE || gShadow.sampler == VK_NULL_HANDLE)
		return 0;

	const SunShadowCsm::CascadeConfig allocCfg = maxCascadeConfig();
	gShadow.cfg = activeCascadeConfig(gvk.sunBuildingShadowsEnabled != 0);
	const uint32 mapSize = allocCfg.mapSize;
	const uint32 cascades = allocCfg.cascadeCount;

	VkImageCreateInfo imgInfo = {};
	imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imgInfo.imageType = VK_IMAGE_TYPE_2D;
	imgInfo.format = VK_FORMAT_D16_UNORM;
	imgInfo.extent = { mapSize, mapSize, 1 };
	imgInfo.mipLevels = 1;
	imgInfo.arrayLayers = cascades;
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

	VkImageViewCreateInfo arrayViewInfo = {};
	arrayViewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	arrayViewInfo.image = gShadow.image;
	arrayViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	arrayViewInfo.format = VK_FORMAT_D16_UNORM;
	arrayViewInfo.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, cascades };
	if(vkCreateImageView(gvk.device, &arrayViewInfo, nil, &gShadow.arrayView) != VK_SUCCESS){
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

	for(uint32 c = 0; c < cascades; ++c){
		VkImageViewCreateInfo lvInfo = {};
		lvInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
		lvInfo.image = gShadow.image;
		lvInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
		lvInfo.format = VK_FORMAT_D16_UNORM;
		lvInfo.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, c, 1 };
		if(vkCreateImageView(gvk.device, &lvInfo, nil, &gShadow.layerViews[c]) != VK_SUCCESS){
			gShadow.failed = 1;
			return 0;
		}
		VkFramebufferCreateInfo fbInfo = {};
		fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		fbInfo.renderPass = gShadow.renderPass;
		fbInfo.attachmentCount = 1;
		fbInfo.pAttachments = &gShadow.layerViews[c];
		fbInfo.width = mapSize;
		fbInfo.height = mapSize;
		fbInfo.layers = 1;
		if(vkCreateFramebuffer(gvk.device, &fbInfo, nil, &gShadow.framebuffers[c]) != VK_SUCCESS){
			gShadow.failed = 1;
			return 0;
		}
	}

	// 1. Opaque & Array layout: 64-byte mat4 push constant.
	{
		VkPushConstantRange pushRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(float32) * 16 };
		VkPipelineLayoutCreateInfo plInfo = {};
		plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		plInfo.pushConstantRangeCount = 1;
		plInfo.pPushConstantRanges = &pushRange;
		if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gShadow.opaqueLayout) != VK_SUCCESS){
			gShadow.failed = 1;
			return 0;
		}
	}
	// 2. Skinned layout: Set 0 = dynamic bone UBO, 64-byte mat4 push constant.
	{
		VkDescriptorSetLayout boneSetLayout = getBoneDescriptorLayout();
		VkPushConstantRange pushRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(float32) * 16 };
		VkPipelineLayoutCreateInfo plInfo = {};
		plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		plInfo.setLayoutCount = boneSetLayout != VK_NULL_HANDLE ? 1u : 0u;
		plInfo.pSetLayouts = boneSetLayout != VK_NULL_HANDLE ? &boneSetLayout : nil;
		plInfo.pushConstantRangeCount = 1;
		plInfo.pPushConstantRanges = &pushRange;
		if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gShadow.skinLayout) != VK_SUCCESS){
			gShadow.failed = 1;
			return 0;
		}
	}
	// 3. Cutout layout: Set 0 = diffuse texture sampler, 80-byte push constant.
	{
		VkDescriptorSetLayout texSetLayout = getTextureDescriptorLayout();
		VkPushConstantRange pushRange = {
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
			0, sizeof(ShadowCutoutPush)
		};
		VkPipelineLayoutCreateInfo plInfo = {};
		plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		plInfo.setLayoutCount = texSetLayout != VK_NULL_HANDLE ? 1u : 0u;
		plInfo.pSetLayouts = texSetLayout != VK_NULL_HANDLE ? &texSetLayout : nil;
		plInfo.pushConstantRangeCount = 1;
		plInfo.pPushConstantRanges = &pushRange;
		if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gShadow.cutoutLayout) != VK_SUCCESS){
			gShadow.failed = 1;
			return 0;
		}
	}

	auto makeModule = [](const uint32_t *spv, size_t bytes) -> VkShaderModule {
		VkShaderModuleCreateInfo mi = {};
		mi.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
		mi.codeSize = bytes;
		mi.pCode = spv;
		VkShaderModule m = VK_NULL_HANDLE;
		vkCreateShaderModule(gvk.device, &mi, nil, &m);
		return m;
	};

	VkShaderModule vertOpaque = makeModule(kShadowVertSpv, sizeof(kShadowVertSpv));
	VkShaderModule vertSkin   = makeModule(kShadowSkinVertSpv, sizeof(kShadowSkinVertSpv));
	VkShaderModule vertCutout = makeModule(kShadowCutoutVertSpv, sizeof(kShadowCutoutVertSpv));
	VkShaderModule fragCutout = makeModule(kShadowCutoutFragSpv, sizeof(kShadowCutoutFragSpv));
	if(!vertOpaque || !vertSkin || !vertCutout || !fragCutout){
		if(vertOpaque) vkDestroyShaderModule(gvk.device, vertOpaque, nil);
		if(vertSkin)   vkDestroyShaderModule(gvk.device, vertSkin, nil);
		if(vertCutout) vkDestroyShaderModule(gvk.device, vertCutout, nil);
		if(fragCutout) vkDestroyShaderModule(gvk.device, fragCutout, nil);
		gShadow.failed = 1;
		return 0;
	}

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

	auto buildDepthPipeline = [&](VkShaderModule vs, VkShaderModule fs,
	                              VkPipelineLayout layout,
	                              const VkVertexInputBindingDescription *bindings, uint32 bCount,
	                              const VkVertexInputAttributeDescription *attrs, uint32 aCount,
	                              VkCullModeFlags cull) -> VkPipeline {
		VkPipelineShaderStageCreateInfo stages[2] = {};
		stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		stages[0].module = vs;
		stages[0].pName = "main";
		uint32 stageCount = 1;
		if(fs != VK_NULL_HANDLE){
			stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
			stages[1].module = fs;
			stages[1].pName = "main";
			stageCount = 2;
		}
		VkPipelineVertexInputStateCreateInfo vi = {};
		vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
		vi.vertexBindingDescriptionCount = bCount;
		vi.pVertexBindingDescriptions = bindings;
		vi.vertexAttributeDescriptionCount = aCount;
		vi.pVertexAttributeDescriptions = attrs;

		VkPipelineRasterizationStateCreateInfo rsLocal = rs;
		rsLocal.cullMode = cull;

		VkGraphicsPipelineCreateInfo gp = {};
		gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
		gp.stageCount = stageCount;
		gp.pStages = stages;
		gp.pVertexInputState = &vi;
		gp.pInputAssemblyState = &ia;
		gp.pViewportState = &vp;
		gp.pRasterizationState = &rsLocal;
		gp.pMultisampleState = &ms;
		gp.pDepthStencilState = &ds;
		gp.pDynamicState = &dyn;
		gp.layout = layout;
		gp.renderPass = gShadow.renderPass;

		VkPipeline outPipe = VK_NULL_HANDLE;
		if(vkCreateGraphicsPipelines(gvk.device, getPipelineCache(), 1, &gp, nil, &outPipe) != VK_SUCCESS)
			return VK_NULL_HANDLE;
		return outPipe;
	};

	// Opaque WorldPos (12B) — double-sided so single-sided GTA III walls/roofs/props cast shadows.
	{
		VkVertexInputBindingDescription b = { 0, sizeof(WorldPos), VK_VERTEX_INPUT_RATE_VERTEX };
		VkVertexInputAttributeDescription a = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(WorldPos, position) };
		gShadow.pipelineOpaque = buildDepthPipeline(vertOpaque, VK_NULL_HANDLE, gShadow.opaqueLayout,
		                                            &b, 1, &a, 1, VK_CULL_MODE_NONE);
	}
	// Batched WorldArrayVertex (40B) & WorldArrayDualVertex (44B)
	{
		VkVertexInputBindingDescription b = { 0, sizeof(WorldArrayVertex), VK_VERTEX_INPUT_RATE_VERTEX };
		VkVertexInputAttributeDescription a = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(WorldArrayVertex, position) };
		gShadow.pipelineArray = buildDepthPipeline(vertOpaque, VK_NULL_HANDLE, gShadow.opaqueLayout,
		                                           &b, 1, &a, 1, VK_CULL_MODE_NONE);
	}
	{
		VkVertexInputBindingDescription b = { 0, sizeof(WorldArrayDualVertex), VK_VERTEX_INPUT_RATE_VERTEX };
		VkVertexInputAttributeDescription a = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(WorldArrayDualVertex, position) };
		gShadow.pipelineArrayDual = buildDepthPipeline(vertOpaque, VK_NULL_HANDLE, gShadow.opaqueLayout,
		                                               &b, 1, &a, 1, VK_CULL_MODE_NONE);
	}
	// Skinned ped SkinVertex (56B)
	{
		VkVertexInputBindingDescription b = { 0, sizeof(SkinVertex), VK_VERTEX_INPUT_RATE_VERTEX };
		VkVertexInputAttributeDescription a[3] = {
			{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT,    (uint32)offsetof(SkinVertex, position) },
			{ 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, (uint32)offsetof(SkinVertex, weights) },
			{ 2, 0, VK_FORMAT_R8G8B8A8_UINT,       (uint32)offsetof(SkinVertex, boneIndices) },
		};
		gShadow.pipelineSkin = buildDepthPipeline(vertSkin, VK_NULL_HANDLE, gShadow.skinLayout,
		                                          &b, 1, a, 3, VK_CULL_MODE_BACK_BIT);
	}
	// Cutout WorldPos + WorldAttrib UV (double-sided for foliage/fences)
	{
		VkVertexInputBindingDescription b[2] = {
			{ 0, sizeof(WorldPos),    VK_VERTEX_INPUT_RATE_VERTEX },
			{ 1, sizeof(WorldAttrib), VK_VERTEX_INPUT_RATE_VERTEX },
		};
		VkVertexInputAttributeDescription a[2] = {
			{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(WorldPos, position) },
			{ 1, 1, VK_FORMAT_R32G32_SFLOAT,    (uint32)offsetof(WorldAttrib, texCoord) },
		};
		gShadow.pipelineCutout = buildDepthPipeline(vertCutout, fragCutout, gShadow.cutoutLayout,
		                                            b, 2, a, 2, VK_CULL_MODE_NONE);
	}
	// Im3DVertex (24B, used by tracked VR hand meshes)
	{
		VkVertexInputBindingDescription b = { 0, sizeof(Im3DVertex), VK_VERTEX_INPUT_RATE_VERTEX };
		VkVertexInputAttributeDescription a = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(Im3DVertex, position) };
		gShadow.pipelineIm3D = buildDepthPipeline(vertOpaque, VK_NULL_HANDLE, gShadow.opaqueLayout,
		                                          &b, 1, &a, 1, VK_CULL_MODE_NONE);
	}

	vkDestroyShaderModule(gvk.device, vertOpaque, nil);
	vkDestroyShaderModule(gvk.device, vertSkin, nil);
	vkDestroyShaderModule(gvk.device, vertCutout, nil);
	vkDestroyShaderModule(gvk.device, fragCutout, nil);

	if(!gShadow.pipelineOpaque){
		gShadow.failed = 1;
		return 0;
	}

	// Clear the newly created shadow map array to 1.0 once so its first read is valid.
	VkCommandBuffer cmd = beginOneShot();
	if(cmd != VK_NULL_HANDLE){
		for(uint32 c = 0; c < cascades; ++c){
			VkClearValue cv = {};
			cv.depthStencil.depth = 1.0f;
			VkRenderPassBeginInfo rpb = {};
			rpb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
			rpb.renderPass = gShadow.renderPass;
			rpb.framebuffer = gShadow.framebuffers[c];
			rpb.renderArea.extent = { mapSize, mapSize };
			rpb.clearValueCount = 1;
			rpb.pClearValues = &cv;
			vkCmdBeginRenderPass(cmd, &rpb, VK_SUBPASS_CONTENTS_INLINE);
			vkCmdEndRenderPass(cmd);
		}
		endOneShot(cmd);
	}

	gShadow.ready = 1;
	VKLOG("directional sun shadow CSM ready (%ux%u x %u cascades, D16 PCF, skin+cutout+array)",
	      mapSize, mapSize, cascades);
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
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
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
prewarmSunShadowPipelines(void)
{
	if(gvk.sunShadowsEnabled)
		ensureFullShadowResources();
}

void
destroySunShadowResources(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		if(gShadow.pipelineOpaque)    vkDestroyPipeline(gvk.device, gShadow.pipelineOpaque, nil);
		if(gShadow.pipelineSkin)      vkDestroyPipeline(gvk.device, gShadow.pipelineSkin, nil);
		if(gShadow.pipelineCutout)    vkDestroyPipeline(gvk.device, gShadow.pipelineCutout, nil);
		if(gShadow.pipelineArray)     vkDestroyPipeline(gvk.device, gShadow.pipelineArray, nil);
		if(gShadow.pipelineArrayDual) vkDestroyPipeline(gvk.device, gShadow.pipelineArrayDual, nil);
		if(gShadow.pipelineIm3D)      vkDestroyPipeline(gvk.device, gShadow.pipelineIm3D, nil);
		if(gShadow.opaqueLayout)      vkDestroyPipelineLayout(gvk.device, gShadow.opaqueLayout, nil);
		if(gShadow.skinLayout)        vkDestroyPipelineLayout(gvk.device, gShadow.skinLayout, nil);
		if(gShadow.cutoutLayout)      vkDestroyPipelineLayout(gvk.device, gShadow.cutoutLayout, nil);
		for(uint32 c = 0; c < SunShadowCsm::kMaxCascades; ++c){
			if(gShadow.framebuffers[c]) vkDestroyFramebuffer(gvk.device, gShadow.framebuffers[c], nil);
			if(gShadow.layerViews[c])   vkDestroyImageView(gvk.device, gShadow.layerViews[c], nil);
		}
		if(gShadow.renderPass)     vkDestroyRenderPass(gvk.device, gShadow.renderPass, nil);
		if(gShadow.arrayView)      vkDestroyImageView(gvk.device, gShadow.arrayView, nil);
		if(gShadow.image)          vkDestroyImage(gvk.device, gShadow.image, nil);
		if(gShadow.memory)         vkFreeMemory(gvk.device, gShadow.memory, nil);
		if(gShadow.sampler)        vkDestroySampler(gvk.device, gShadow.sampler, nil);
		if(gShadow.fallbackView)   vkDestroyImageView(gvk.device, gShadow.fallbackView, nil);
		if(gShadow.fallbackImage)  vkDestroyImage(gvk.device, gShadow.fallbackImage, nil);
		if(gShadow.fallbackMemory) vkFreeMemory(gvk.device, gShadow.fallbackMemory, nil);
	}
	gShadow = {};
	gShadowCasters.clear();
}

VkImageView
getSunShadowView(void)
{
	if(gvk.sunShadowsEnabled && gShadow.ready && gShadow.arrayView != VK_NULL_HANDLE)
		return gShadow.arrayView;
	return gShadow.fallbackView;
}

VkSampler
getSunShadowSampler(void)
{
	return gShadow.sampler;
}

float32
getSunShadowFrameRange(void)
{
	return gShadow.frameActive ? gShadow.frameRange : 0.0f;
}

static void
updateSunShadowSceneData(const float32 sunDirPlay[3],
                         const float32 focusPosPlay[3],
                         SceneData *scene)
{
	gShadow.frameActive = 0;
	gShadow.frameRange = 0.0f;
	if(!scene)
		return;
	memset(scene->sunShadowParams, 0, sizeof(scene->sunShadowParams));
	memset(scene->sunShadowSplits, 0, sizeof(scene->sunShadowSplits));
	if(!gvk.sunShadowsEnabled || !gvk.firstPersonActive)
		return;
	if(!ensureFullShadowResources())
		return;

	gShadow.cfg = activeCascadeConfig(gvk.sunBuildingShadowsEnabled != 0);
	if(!SunShadowCsm::BuildCascades(gShadow.frameLightVp, sunDirPlay, focusPosPlay, gShadow.cfg))
		return;

	gShadow.frameActive = 1;
	gShadow.frameRange = SunShadowCsm::ActiveFadeDistance(gShadow.cfg);
	for(uint32 c = 0; c < SunShadowCsm::kMaxCascades; ++c)
		memcpy(scene->sunShadowViewProj[c], gShadow.frameLightVp[c], sizeof(float32) * 16);

	scene->sunShadowParams[0] = 1.0f;
	scene->sunShadowParams[1] = 1.0f / (float32)gShadow.cfg.mapSize;
	scene->sunShadowParams[2] = (float32)gShadow.cfg.cascadeCount;
	scene->sunShadowParams[3] = 0.0014f;

	scene->sunShadowSplits[0] = gShadow.cfg.halfExtents[0];
	scene->sunShadowSplits[1] = gShadow.cfg.halfExtents[1];
	scene->sunShadowSplits[2] = gShadow.cfg.halfExtents[2];
	scene->sunShadowSplits[3] = gShadow.frameRange;
}

void
prepareSunShadowSceneData(const float32 sunDirPlay[3],
                          const float32 focusPosPlay[3],
                          SceneData *scene)
{
	gShadowCasters.clear();
	updateSunShadowSceneData(sunDirPlay, focusPosPlay, scene);
}

void
refreshSunShadowSceneData(const float32 sunDirPlay[3],
                          const float32 focusPosPlay[3],
                          SceneData *scene)
{
	updateSunShadowSceneData(sunDirPlay, focusPosPlay, scene);
}

static bool
pushShadowCasterCommon(ShadowCaster &c, const float32 model[16], bool32 largeBounds = 0)
{
	if(!gShadow.frameActive || !gvk.sunShadowsEnabled || !gvk.firstPersonActive ||
	   gvk.wristPanelOffscreen || c.vbo == VK_NULL_HANDLE || c.ibo == VK_NULL_HANDLE ||
	   c.indexCount == 0 || gShadowCasters.size() >= kMaxShadowCasters)
		return false;
	const uint32 lastC = gShadow.cfg.cascadeCount > 0 ? (gShadow.cfg.cascadeCount - 1u) : 0u;
	const float32 boundPad = largeBounds ? 60.0f : 10.0f;
	const float32 maxRange = gShadow.cfg.halfExtents[lastC] + boundPad;
	const float32 dx = model[12] - gvk.headPosition[0];
	const float32 dy = model[13] - gvk.headPosition[1];
	const float32 dz = model[14] - gvk.headPosition[2];
	const float32 distSq = dx*dx + dy*dy + dz*dz;
	if(distSq > maxRange * maxRange)
		return false;
	// Large building meshes can span 40-60m from their origin; keep them eligible
	// for inner cascades when within maxRange so overhangs cast shadows nearby.
	c.distSq = largeBounds ? 0.0f : distSq;
	SunShadowCsm::SanitizeAffineModel(c.model, model);
	gShadowCasters.push_back(c);
	return true;
}

void
recordSunShadowCaster(VkBuffer vbo, VkBuffer ibo, uint32 indexCount,
                      uint32 firstIndex, const float32 model[16],
                      bool32 largeBounds)
{
	ShadowCaster c = {};
	c.vbo = vbo;
	c.ibo = ibo;
	c.indexCount = indexCount;
	c.firstIndex = firstIndex;
	c.kind = CASTER_OPAQUE;
	pushShadowCasterCommon(c, model, largeBounds);
}

void
recordSunShadowCasterSkinned(VkBuffer vbo, VkBuffer ibo, uint32 indexCount,
                             uint32 firstIndex, const float32 model[16],
                             uint32 boneDynamicOffset)
{
	if(gShadow.pipelineSkin == VK_NULL_HANDLE)
		return;
	ShadowCaster c = {};
	c.vbo = vbo;
	c.ibo = ibo;
	c.indexCount = indexCount;
	c.firstIndex = firstIndex;
	c.boneOffset = boneDynamicOffset;
	c.kind = CASTER_SKINNED;
	pushShadowCasterCommon(c, model);
}

void
recordSunShadowCasterCutout(VkBuffer vbo, VkDeviceSize attribOffset,
                            VkBuffer ibo, uint32 indexCount,
                            uint32 firstIndex, const float32 model[16],
                            VkDescriptorSet textureSet, float32 alphaRef)
{
	if(gShadow.pipelineCutout == VK_NULL_HANDLE || textureSet == VK_NULL_HANDLE)
		return;
	ShadowCaster c = {};
	c.vbo = vbo;
	c.attribOffset = attribOffset;
	c.ibo = ibo;
	c.indexCount = indexCount;
	c.firstIndex = firstIndex;
	c.textureSet = textureSet;
	c.alphaRef = alphaRef > 0.01f ? alphaRef : 0.35f;
	c.kind = CASTER_CUTOUT;
	pushShadowCasterCommon(c, model);
}

void
recordSunShadowCasterArray(VkBuffer vbo, VkBuffer ibo,
                           VkDeviceSize indexOffset, uint32 indexCount,
                           uint32 firstIndex, const float32 model[16],
                           bool32 isDual)
{
	ShadowCaster c = {};
	c.vbo = vbo;
	c.ibo = ibo;
	c.iboOffset = indexOffset;
	c.indexCount = indexCount;
	c.firstIndex = firstIndex;
	c.kind = isDual ? CASTER_ARRAY_DUAL : CASTER_ARRAY;
	if((isDual && gShadow.pipelineArrayDual == VK_NULL_HANDLE) ||
	   (!isDual && gShadow.pipelineArray == VK_NULL_HANDLE))
		return;
	// Static array batches span city blocks (their model origin is the camera fold),
	// so bypass the per-entity distance reject for array batches.
	if(!gShadow.frameActive || !gvk.sunShadowsEnabled || !gvk.firstPersonActive ||
	   gvk.wristPanelOffscreen || vbo == VK_NULL_HANDLE || ibo == VK_NULL_HANDLE ||
	   indexCount == 0 || gShadowCasters.size() >= kMaxShadowCasters)
		return;
	c.distSq = 0.0f;
	SunShadowCsm::SanitizeAffineModel(c.model, model);
	gShadowCasters.push_back(c);
}

void
recordSunShadowCasterIm3D(VkBuffer vbo, VkDeviceSize vboOffset,
                          VkBuffer ibo, VkDeviceSize iboOffset,
                          uint32 indexCount, const float32 model[16])
{
	if(gShadow.pipelineIm3D == VK_NULL_HANDLE ||
	   !gShadow.frameActive || !gvk.sunShadowsEnabled || !gvk.firstPersonActive ||
	   gvk.wristPanelOffscreen || vbo == VK_NULL_HANDLE || ibo == VK_NULL_HANDLE ||
	   indexCount == 0 || gShadowCasters.size() >= kMaxShadowCasters)
		return;
	// Im3D hand meshes pass world-space vertices with model == worldToPlay,
	// whose translation is the world origin (~1 km away from headPosition).
	ShadowCaster c = {};
	c.vbo = vbo;
	c.vboOffset = vboOffset;
	c.ibo = ibo;
	c.iboOffset = iboOffset;
	c.indexCount = indexCount;
	c.firstIndex = 0;
	c.kind = CASTER_IM3D;
	c.distSq = 0.0f;
	SunShadowCsm::SanitizeAffineModel(c.model, model);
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

bool32
recordSunShadowCommandBuffer(VkCommandBuffer cmd)
{
	if(!gShadow.frameActive || !gShadow.ready || cmd == VK_NULL_HANDLE)
		return 0;

	vkResetCommandBuffer(cmd, 0);
	VkCommandBufferBeginInfo beginInfo = {};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if(vkBeginCommandBuffer(cmd, &beginInfo) != VK_SUCCESS)
		return 0;

	const uint32 mapSize = gShadow.cfg.mapSize;
	const uint32 cascades = gShadow.cfg.cascadeCount;
	const VkDescriptorSet boneSet = getBoneDescriptor();

	VkViewport vp = {};
	vp.width = (float32)mapSize;
	vp.height = (float32)mapSize;
	vp.maxDepth = 1.0f;
	VkRect2D sc = {};
	sc.extent = { mapSize, mapSize };

	for(uint32 ci = 0; ci < cascades; ++ci){
		VkClearValue clearDepth = {};
		clearDepth.depthStencil.depth = 1.0f;
		VkRenderPassBeginInfo rpInfo = {};
		rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		rpInfo.renderPass = gShadow.renderPass;
		rpInfo.framebuffer = gShadow.framebuffers[ci];
		rpInfo.renderArea.extent = { mapSize, mapSize };
		rpInfo.clearValueCount = 1;
		rpInfo.pClearValues = &clearDepth;
		vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

		vkCmdSetViewport(cmd, 0, 1, &vp);
		vkCmdSetScissor(cmd, 0, 1, &sc);

		const float32 cascadeBound = gShadow.cfg.halfExtents[ci] + 10.0f;
		const float32 cascadeBoundSq = cascadeBound * cascadeBound;
		const float32 *lightVp = gShadow.frameLightVp[ci];

		VkPipeline activePipe = VK_NULL_HANDLE;
		VkBuffer lastVbo = VK_NULL_HANDLE;
		VkDeviceSize lastVboOffset = ~VkDeviceSize(0);
		VkDeviceSize lastAttrib = ~VkDeviceSize(0);
		VkBuffer lastIbo = VK_NULL_HANDLE;
		VkDeviceSize lastIboOffset = ~VkDeviceSize(0);
		VkIndexType lastIboType = VK_INDEX_TYPE_UINT16;
		VkDescriptorSet lastTexSet = VK_NULL_HANDLE;

		for(const ShadowCaster &c : gShadowCasters){
			if(c.distSq > cascadeBoundSq)
				continue;

			VkPipeline wantPipe = gShadow.pipelineOpaque;
			if(c.kind == CASTER_SKINNED)      wantPipe = gShadow.pipelineSkin;
			else if(c.kind == CASTER_CUTOUT)  wantPipe = gShadow.pipelineCutout;
			else if(c.kind == CASTER_ARRAY)   wantPipe = gShadow.pipelineArray;
			else if(c.kind == CASTER_ARRAY_DUAL) wantPipe = gShadow.pipelineArrayDual;
			else if(c.kind == CASTER_IM3D)    wantPipe = gShadow.pipelineIm3D;
			if(wantPipe == VK_NULL_HANDLE)
				continue;

			if(wantPipe != activePipe){
				vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, wantPipe);
				activePipe = wantPipe;
				lastVbo = VK_NULL_HANDLE;
				lastVboOffset = ~VkDeviceSize(0);
				lastAttrib = ~VkDeviceSize(0);
				lastTexSet = VK_NULL_HANDLE;
			}

			if(c.kind == CASTER_CUTOUT){
				if(c.vbo != lastVbo || c.attribOffset != lastAttrib){
					const VkBuffer bufs[2] = { c.vbo, c.vbo };
					const VkDeviceSize offs[2] = { 0, c.attribOffset };
					vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
					lastVbo = c.vbo;
					lastVboOffset = 0;
					lastAttrib = c.attribOffset;
				}
				if(c.textureSet != lastTexSet){
					vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
					                        gShadow.cutoutLayout, 0, 1, &c.textureSet, 0, nil);
					lastTexSet = c.textureSet;
				}
			}else{
				if(c.vbo != lastVbo || c.vboOffset != lastVboOffset){
					vkCmdBindVertexBuffers(cmd, 0, 1, &c.vbo, &c.vboOffset);
					lastVbo = c.vbo;
					lastVboOffset = c.vboOffset;
				}
				if(c.kind == CASTER_SKINNED && boneSet != VK_NULL_HANDLE){
					vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
					                        gShadow.skinLayout, 0, 1, &boneSet, 1, &c.boneOffset);
				}
			}

			const VkIndexType iboType =
				(c.kind == CASTER_ARRAY || c.kind == CASTER_ARRAY_DUAL)
					? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
			if(c.ibo != lastIbo || c.iboOffset != lastIboOffset || iboType != lastIboType){
				vkCmdBindIndexBuffer(cmd, c.ibo, c.iboOffset, iboType);
				lastIbo = c.ibo;
				lastIboOffset = c.iboOffset;
				lastIboType = iboType;
			}

			if(c.kind == CASTER_CUTOUT){
				ShadowCutoutPush push = {};
				matMul4(push.lightMvp, lightVp, c.model);
				push.alphaParams[0] = c.alphaRef;
				vkCmdPushConstants(cmd, gShadow.cutoutLayout,
				                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
				                   0, sizeof(push), &push);
			}else{
				float32 mvp[16];
				matMul4(mvp, lightVp, c.model);
				VkPipelineLayout layout = (c.kind == CASTER_SKINNED)
					? gShadow.skinLayout : gShadow.opaqueLayout;
				vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT,
				                   0, sizeof(mvp), mvp);
			}
			vkCmdDrawIndexed(cmd, c.indexCount, 1, c.firstIndex, 0, 0);
		}
		vkCmdEndRenderPass(cmd);
	}

	gShadowCasters.clear();
	gShadow.frameActive = 0;
	if(vkEndCommandBuffer(cmd) != VK_SUCCESS)
		return 0;
	return 1;
}

} // namespace vulkan
} // namespace rw
#endif
