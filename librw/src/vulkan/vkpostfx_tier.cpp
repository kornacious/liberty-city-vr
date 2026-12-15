#include <math.h>
#include <string.h>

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
#include "vkpostfx_tier.h"

static const uint32_t kTierPostFxVertSpv[] =
#include "rw_postfx_vert.h"
;
static const uint32_t kBloomDownFragSpv[] =
#include "rw_bloom_down_frag.h"
;
static const uint32_t kBloomUpFragSpv[] =
#include "rw_bloom_up_frag.h"
;
static const uint32_t kDepthResolveFragSpv[] =
#include "rw_depth_resolve_frag.h"
;
static const uint32_t kDepthResolveMsaaFragSpv[] =
#include "rw_depth_resolve_msaa_frag.h"
;
static const uint32_t kGtaoFragSpv[] =
#include "rw_gtao_frag.h"
;
static const uint32_t kGtaoBlurFragSpv[] =
#include "rw_gtao_blur_frag.h"
;

namespace rw {
namespace vulkan {
namespace {

constexpr uint32 kBloomMipCount = 5u;

struct ImageSlot {
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkImageView view = VK_NULL_HANDLE;
	VkFramebuffer fb = VK_NULL_HANDLE;
	uint32 width = 0;
	uint32 height = 0;
};

struct GtaoPushData {
	float32 params[4];
	float32 projScaleOffset[2][4];
	float32 depthUnproj[2][4];
};

struct TierState {
	bool32 fallbacksReady = 0;
	VkSampler linearSampler = VK_NULL_HANDLE;
	VkSampler nearestSampler = VK_NULL_HANDLE;

	// 1x1 stereo array fallbacks (black for bloom, white for GTAO & envDepth).
	ImageSlot blackFallback;
	ImageSlot whiteFallback;

	// Shared descriptor layouts & pool.
	VkDescriptorSetLayout oneTexLayout = VK_NULL_HANDLE;
	VkDescriptorSetLayout twoTexLayout = VK_NULL_HANDLE;
	VkDescriptorPool descPool = VK_NULL_HANDLE;

	// Half-res R32_SFLOAT depth resolve (per FrameContext so prevFrame is intact for SSR).
	bool32 depthTierReady = 0;
	bool32 depthTierFailed = 0;
	uint32 depthSrcW = 0, depthSrcH = 0;
	VkRenderPass depthResolvePass = VK_NULL_HANDLE;
	VkPipelineLayout depthResolveLayout = VK_NULL_HANDLE;
	VkPipeline depthResolvePipe = VK_NULL_HANDLE;
	VkPipeline depthResolveMsaaPipe = VK_NULL_HANDLE;
	ImageSlot halfDepth[NUM_FRAME_CONTEXTS];
	VkDescriptorSet depthSrcSet[NUM_FRAME_CONTEXTS] = {};
	VkImageView boundDepthSrcView[NUM_FRAME_CONTEXTS] = {};
	bool32 halfDepthValid[NUM_FRAME_CONTEXTS] = {};

	// Half-res GTAO + bilateral blur.
	bool32 gtaoReady = 0;
	bool32 gtaoFailed = 0;
	VkRenderPass gtaoPass = VK_NULL_HANDLE;
	VkPipelineLayout gtaoLayout = VK_NULL_HANDLE;
	VkPipelineLayout gtaoBlurLayout = VK_NULL_HANDLE;
	VkPipeline gtaoPipe = VK_NULL_HANDLE;
	VkPipeline gtaoBlurPipe = VK_NULL_HANDLE;
	ImageSlot gtaoRaw;
	ImageSlot gtaoBlur;
	VkDescriptorSet gtaoInputSet[NUM_FRAME_CONTEXTS] = {};
	VkDescriptorSet gtaoBlurSet[NUM_FRAME_CONTEXTS] = {};
	VkImageView boundGtaoInputView[NUM_FRAME_CONTEXTS] = {};
	VkImageView boundGtaoBlurRawView[NUM_FRAME_CONTEXTS] = {};
	VkImageView boundGtaoBlurDepthView[NUM_FRAME_CONTEXTS] = {};
	bool32 gtaoRecordedThisFrame = 0;

	// 5-mip Dual-Filter Kawase HDR Bloom Pyramid.
	bool32 bloomReady = 0;
	bool32 bloomFailed = 0;
	uint32 bloomSrcW = 0, bloomSrcH = 0;
	VkRenderPass bloomDownPass = VK_NULL_HANDLE;
	VkRenderPass bloomUpPass = VK_NULL_HANDLE;
	VkPipelineLayout bloomLayout = VK_NULL_HANDLE;
	VkPipeline bloomDownPipe = VK_NULL_HANDLE;
	VkPipeline bloomUpPipe = VK_NULL_HANDLE;
	ImageSlot bloomMips[kBloomMipCount];
	VkFramebuffer bloomUpFb[kBloomMipCount] = {};
	VkDescriptorSet bloomSceneSet[NUM_FRAME_CONTEXTS] = {};
	VkImageView boundBloomSceneView[NUM_FRAME_CONTEXTS] = {};
	VkDescriptorSet bloomMipSet[kBloomMipCount] = {};
	bool32 bloomRecordedThisFrame = 0;
};

TierState gTier;

static uint32
multiviewMask(void)
{
	return gvk.viewCount >= 2 ? 0x3u : 0x1u;
}

static bool32
createArrayImage(ImageSlot &slot, uint32 w, uint32 h, VkFormat fmt,
                 VkImageUsageFlags usage, VkRenderPass fbPass)
{
	slot.width = w > 0 ? w : 1u;
	slot.height = h > 0 ? h : 1u;
	VkImageCreateInfo ii = {};
	ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	ii.imageType = VK_IMAGE_TYPE_2D;
	ii.format = fmt;
	ii.extent = { slot.width, slot.height, 1 };
	ii.mipLevels = 1;
	ii.arrayLayers = gvk.viewCount > 0 ? gvk.viewCount : 1u;
	ii.samples = VK_SAMPLE_COUNT_1_BIT;
	ii.tiling = VK_IMAGE_TILING_OPTIMAL;
	ii.usage = usage;
	ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &ii, nil, &slot.image) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(gvk.device, slot.image, &req);
	uint32 memType = 0;
	if(!findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &memType))
		return 0;
	VkMemoryAllocateInfo ai = {};
	ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	ai.allocationSize = req.size;
	ai.memoryTypeIndex = memType;
	if(vkAllocateMemory(gvk.device, &ai, nil, &slot.memory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, slot.image, slot.memory, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo vi = {};
	vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	vi.image = slot.image;
	vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	vi.format = fmt;
	vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, ii.arrayLayers };
	if(vkCreateImageView(gvk.device, &vi, nil, &slot.view) != VK_SUCCESS)
		return 0;

	if(fbPass != VK_NULL_HANDLE){
		VkFramebufferCreateInfo fi = {};
		fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		fi.renderPass = fbPass;
		fi.attachmentCount = 1;
		fi.pAttachments = &slot.view;
		fi.width = slot.width;
		fi.height = slot.height;
		fi.layers = 1;
		if(vkCreateFramebuffer(gvk.device, &fi, nil, &slot.fb) != VK_SUCCESS)
			return 0;
	}
	return 1;
}

static void
destroyImageSlot(ImageSlot &slot)
{
	if(gvk.device != VK_NULL_HANDLE){
		if(slot.fb)     vkDestroyFramebuffer(gvk.device, slot.fb, nil);
		if(slot.view)   vkDestroyImageView(gvk.device, slot.view, nil);
		if(slot.image)  vkDestroyImage(gvk.device, slot.image, nil);
		if(slot.memory) vkFreeMemory(gvk.device, slot.memory, nil);
	}
	slot = {};
}

static VkRenderPass
createMultiviewColorPass(VkFormat fmt, VkAttachmentLoadOp loadOp,
                         VkImageLayout initLayout, VkImageLayout finalLayout)
{
	VkAttachmentDescription att = {};
	att.format = fmt;
	att.samples = VK_SAMPLE_COUNT_1_BIT;
	att.loadOp = loadOp;
	att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	att.initialLayout = initLayout;
	att.finalLayout = finalLayout;

	VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
	VkSubpassDescription sub = {};
	sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	sub.colorAttachmentCount = 1;
	sub.pColorAttachments = &ref;

	VkSubpassDependency deps[2] = {};
	deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	deps[0].dstSubpass = 0;
	deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
	                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
	                        VK_ACCESS_SHADER_READ_BIT;
	deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
	                        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
	                        VK_ACCESS_SHADER_READ_BIT;

	deps[1].srcSubpass = 0;
	deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

	const uint32 mask = multiviewMask();
	VkRenderPassMultiviewCreateInfo mv = {};
	mv.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
	mv.subpassCount = 1;
	mv.pViewMasks = &mask;
	mv.correlationMaskCount = 1;
	mv.pCorrelationMasks = &mask;

	VkRenderPassCreateInfo rpi = {};
	rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rpi.pNext = gvk.viewCount > 1 ? &mv : nil;
	rpi.attachmentCount = 1;
	rpi.pAttachments = &att;
	rpi.subpassCount = 1;
	rpi.pSubpasses = &sub;
	rpi.dependencyCount = 2;
	rpi.pDependencies = deps;

	VkRenderPass rp = VK_NULL_HANDLE;
	vkCreateRenderPass(gvk.device, &rpi, nil, &rp);
	return rp;
}

static VkPipeline
createFullscreenPipe(const uint32_t *fragSpv, size_t fragBytes,
                     VkPipelineLayout layout, VkRenderPass pass,
                     bool32 additiveBlend)
{
	VkShaderModuleCreateInfo vmi = {};
	vmi.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	vmi.codeSize = sizeof(kTierPostFxVertSpv);
	vmi.pCode = kTierPostFxVertSpv;
	VkShaderModule vs = VK_NULL_HANDLE;
	if(vkCreateShaderModule(gvk.device, &vmi, nil, &vs) != VK_SUCCESS)
		return VK_NULL_HANDLE;

	VkShaderModuleCreateInfo fmi = {};
	fmi.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	fmi.codeSize = fragBytes;
	fmi.pCode = fragSpv;
	VkShaderModule fs = VK_NULL_HANDLE;
	if(vkCreateShaderModule(gvk.device, &fmi, nil, &fs) != VK_SUCCESS){
		vkDestroyShaderModule(gvk.device, vs, nil);
		return VK_NULL_HANDLE;
	}

	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vs;
	stages[0].pName = "main";
	stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = fs;
	stages[1].pName = "main";

	VkPipelineVertexInputStateCreateInfo vi = {};
	vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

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
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rs.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo ms = {};
	ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineColorBlendAttachmentState ba = {};
	ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                    VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	if(additiveBlend){
		ba.blendEnable = VK_TRUE;
		ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
		ba.colorBlendOp = VK_BLEND_OP_ADD;
		ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		ba.alphaBlendOp = VK_BLEND_OP_ADD;
	}
	VkPipelineColorBlendStateCreateInfo cb = {};
	cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	cb.attachmentCount = 1;
	cb.pAttachments = &ba;

	const VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dyn = {};
	dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dyn.dynamicStateCount = 2;
	dyn.pDynamicStates = dynStates;

	VkGraphicsPipelineCreateInfo gp = {};
	gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	gp.stageCount = 2;
	gp.pStages = stages;
	gp.pVertexInputState = &vi;
	gp.pInputAssemblyState = &ia;
	gp.pViewportState = &vp;
	gp.pRasterizationState = &rs;
	gp.pMultisampleState = &ms;
	gp.pColorBlendState = &cb;
	gp.pDynamicState = &dyn;
	gp.layout = layout;
	gp.renderPass = pass;

	VkPipeline pipe = VK_NULL_HANDLE;
	vkCreateGraphicsPipelines(gvk.device, getPipelineCache(), 1, &gp, nil, &pipe);
	vkDestroyShaderModule(gvk.device, vs, nil);
	vkDestroyShaderModule(gvk.device, fs, nil);
	return pipe;
}

static bool32
ensureSharedTierInfra(void)
{
	if(gTier.descPool != VK_NULL_HANDLE)
		return 1;
	VkDescriptorSetLayoutBinding b1 = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nil };
	VkDescriptorSetLayoutCreateInfo li1 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nil, 0, 1, &b1 };
	if(vkCreateDescriptorSetLayout(gvk.device, &li1, nil, &gTier.oneTexLayout) != VK_SUCCESS)
		return 0;

	VkDescriptorSetLayoutBinding b2[2] = {
		{ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nil },
		{ 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nil },
	};
	VkDescriptorSetLayoutCreateInfo li2 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nil, 0, 2, b2 };
	if(vkCreateDescriptorSetLayout(gvk.device, &li2, nil, &gTier.twoTexLayout) != VK_SUCCESS)
		return 0;

	VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 };
	VkDescriptorPoolCreateInfo pi = {};
	pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	pi.maxSets = 32;
	pi.poolSizeCount = 1;
	pi.pPoolSizes = &ps;
	if(vkCreateDescriptorPool(gvk.device, &pi, nil, &gTier.descPool) != VK_SUCCESS)
		return 0;
	return 1;
}

static void
updateOneTexSet(VkDescriptorSet set, VkSampler sampler, VkImageView view,
                VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
{
	VkDescriptorImageInfo ii = { sampler, view, layout };
	VkWriteDescriptorSet w = {};
	w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	w.dstSet = set;
	w.dstBinding = 0;
	w.descriptorCount = 1;
	w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	w.pImageInfo = &ii;
	vkUpdateDescriptorSets(gvk.device, 1, &w, 0, nil);
}

static bool32
ensureDepthTierResources(uint32 srcW, uint32 srcH)
{
	if(gTier.depthTierReady && gTier.depthSrcW == srcW && gTier.depthSrcH == srcH)
		return 1;
	if(gTier.depthTierFailed || !ensureSharedTierInfra())
		return 0;

	if(gTier.depthResolvePass == VK_NULL_HANDLE){
		gTier.depthResolvePass = createMultiviewColorPass(
			VK_FORMAT_R32_SFLOAT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		VkPushConstantRange pr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float32) * 4 };
		VkPipelineLayoutCreateInfo pli = {};
		pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pli.setLayoutCount = 1;
		pli.pSetLayouts = &gTier.oneTexLayout;
		pli.pushConstantRangeCount = 1;
		pli.pPushConstantRanges = &pr;
		if(!gTier.depthResolvePass ||
		   vkCreatePipelineLayout(gvk.device, &pli, nil, &gTier.depthResolveLayout) != VK_SUCCESS){
			gTier.depthTierFailed = 1;
			return 0;
		}
		gTier.depthResolvePipe = createFullscreenPipe(
			kDepthResolveFragSpv, sizeof(kDepthResolveFragSpv),
			gTier.depthResolveLayout, gTier.depthResolvePass, 0);
		gTier.depthResolveMsaaPipe = createFullscreenPipe(
			kDepthResolveMsaaFragSpv, sizeof(kDepthResolveMsaaFragSpv),
			gTier.depthResolveLayout, gTier.depthResolvePass, 0);
		if(!gTier.depthResolvePipe || !gTier.depthResolveMsaaPipe){
			gTier.depthTierFailed = 1;
			return 0;
		}
		VkDescriptorSetAllocateInfo ai = {
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nil, gTier.descPool, 1, &gTier.oneTexLayout
		};
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i){
			if(vkAllocateDescriptorSets(gvk.device, &ai, &gTier.depthSrcSet[i]) != VK_SUCCESS){
				gTier.depthTierFailed = 1;
				return 0;
			}
		}
	}

	if(gTier.depthTierReady)
		vkDeviceWaitIdle(gvk.device);
	const uint32 hw = srcW > 1 ? (srcW / 2u) : 1u;
	const uint32 hh = srcH > 1 ? (srcH / 2u) : 1u;
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i){
		destroyImageSlot(gTier.halfDepth[i]);
		gTier.halfDepthValid[i] = 0;
		gTier.boundDepthSrcView[i] = VK_NULL_HANDLE;
		gTier.boundGtaoInputView[i] = VK_NULL_HANDLE;
		gTier.boundGtaoBlurDepthView[i] = VK_NULL_HANDLE;
		if(!createArrayImage(gTier.halfDepth[i], hw, hh, VK_FORMAT_R32_SFLOAT,
		                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		                     gTier.depthResolvePass)){
			gTier.depthTierFailed = 1;
			return 0;
		}
	}
	gTier.depthSrcW = srcW;
	gTier.depthSrcH = srcH;
	gTier.depthTierReady = 1;
	return 1;
}

static bool32
ensureGtaoResources(uint32 hw, uint32 hh)
{
	if(gTier.gtaoReady && gTier.gtaoRaw.width == hw && gTier.gtaoRaw.height == hh)
		return 1;
	if(gTier.gtaoFailed || !ensureSharedTierInfra())
		return 0;

	if(gTier.gtaoPass == VK_NULL_HANDLE){
		gTier.gtaoPass = createMultiviewColorPass(
			VK_FORMAT_R8_UNORM, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		VkPushConstantRange prGtao = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GtaoPushData) };
		VkPipelineLayoutCreateInfo pli1 = {};
		pli1.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pli1.setLayoutCount = 1;
		pli1.pSetLayouts = &gTier.oneTexLayout;
		pli1.pushConstantRangeCount = 1;
		pli1.pPushConstantRanges = &prGtao;

		VkPushConstantRange prBlur = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float32) * 4 };
		VkPipelineLayoutCreateInfo pli2 = {};
		pli2.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pli2.setLayoutCount = 1;
		pli2.pSetLayouts = &gTier.twoTexLayout;
		pli2.pushConstantRangeCount = 1;
		pli2.pPushConstantRanges = &prBlur;

		if(!gTier.gtaoPass ||
		   vkCreatePipelineLayout(gvk.device, &pli1, nil, &gTier.gtaoLayout) != VK_SUCCESS ||
		   vkCreatePipelineLayout(gvk.device, &pli2, nil, &gTier.gtaoBlurLayout) != VK_SUCCESS){
			gTier.gtaoFailed = 1;
			return 0;
		}
		gTier.gtaoPipe = createFullscreenPipe(
			kGtaoFragSpv, sizeof(kGtaoFragSpv), gTier.gtaoLayout, gTier.gtaoPass, 0);
		gTier.gtaoBlurPipe = createFullscreenPipe(
			kGtaoBlurFragSpv, sizeof(kGtaoBlurFragSpv), gTier.gtaoBlurLayout, gTier.gtaoPass, 0);
		if(!gTier.gtaoPipe || !gTier.gtaoBlurPipe){
			gTier.gtaoFailed = 1;
			return 0;
		}
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i){
			VkDescriptorSetAllocateInfo ai1 = {
				VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nil, gTier.descPool, 1, &gTier.oneTexLayout
			};
			VkDescriptorSetAllocateInfo ai2 = {
				VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nil, gTier.descPool, 1, &gTier.twoTexLayout
			};
			if(vkAllocateDescriptorSets(gvk.device, &ai1, &gTier.gtaoInputSet[i]) != VK_SUCCESS ||
			   vkAllocateDescriptorSets(gvk.device, &ai2, &gTier.gtaoBlurSet[i]) != VK_SUCCESS){
				gTier.gtaoFailed = 1;
				return 0;
			}
		}
	}

	if(gTier.gtaoReady)
		vkDeviceWaitIdle(gvk.device);
	destroyImageSlot(gTier.gtaoRaw);
	destroyImageSlot(gTier.gtaoBlur);
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i)
		gTier.boundGtaoBlurRawView[i] = VK_NULL_HANDLE;
	if(!createArrayImage(gTier.gtaoRaw, hw, hh, VK_FORMAT_R8_UNORM,
	                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
	                     gTier.gtaoPass) ||
	   !createArrayImage(gTier.gtaoBlur, hw, hh, VK_FORMAT_R8_UNORM,
	                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
	                     gTier.gtaoPass)){
		gTier.gtaoFailed = 1;
		return 0;
	}
	gTier.gtaoReady = 1;
	VKLOG("PCVR half-res GTAO ready (%ux%u R8_UNORM)", hw, hh);
	return 1;
}

static bool32
ensureBloomResources(uint32 srcW, uint32 srcH)
{
	if(gTier.bloomReady && gTier.bloomSrcW == srcW && gTier.bloomSrcH == srcH)
		return 1;
	if(gTier.bloomFailed || !ensureSharedTierInfra())
		return 0;

	if(gTier.bloomDownPass == VK_NULL_HANDLE){
		gTier.bloomDownPass = createMultiviewColorPass(
			VK_FORMAT_R16G16B16A16_SFLOAT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
			VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		gTier.bloomUpPass = createMultiviewColorPass(
			VK_FORMAT_R16G16B16A16_SFLOAT, VK_ATTACHMENT_LOAD_OP_LOAD,
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		VkPushConstantRange pr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float32) * 4 };
		VkPipelineLayoutCreateInfo pli = {};
		pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pli.setLayoutCount = 1;
		pli.pSetLayouts = &gTier.oneTexLayout;
		pli.pushConstantRangeCount = 1;
		pli.pPushConstantRanges = &pr;
		if(!gTier.bloomDownPass || !gTier.bloomUpPass ||
		   vkCreatePipelineLayout(gvk.device, &pli, nil, &gTier.bloomLayout) != VK_SUCCESS){
			gTier.bloomFailed = 1;
			return 0;
		}
		gTier.bloomDownPipe = createFullscreenPipe(
			kBloomDownFragSpv, sizeof(kBloomDownFragSpv), gTier.bloomLayout, gTier.bloomDownPass, 0);
		gTier.bloomUpPipe = createFullscreenPipe(
			kBloomUpFragSpv, sizeof(kBloomUpFragSpv), gTier.bloomLayout, gTier.bloomUpPass, 1);
		if(!gTier.bloomDownPipe || !gTier.bloomUpPipe){
			gTier.bloomFailed = 1;
			return 0;
		}
		VkDescriptorSetAllocateInfo ai = {
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nil, gTier.descPool, 1, &gTier.oneTexLayout
		};
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i){
			if(vkAllocateDescriptorSets(gvk.device, &ai, &gTier.bloomSceneSet[i]) != VK_SUCCESS){
				gTier.bloomFailed = 1;
				return 0;
			}
		}
		for(uint32 m = 0; m < kBloomMipCount; ++m){
			if(vkAllocateDescriptorSets(gvk.device, &ai, &gTier.bloomMipSet[m]) != VK_SUCCESS){
				gTier.bloomFailed = 1;
				return 0;
			}
		}
	}

	if(gTier.bloomReady)
		vkDeviceWaitIdle(gvk.device);
	uint32 mw = srcW > 1 ? (srcW / 2u) : 1u;
	uint32 mh = srcH > 1 ? (srcH / 2u) : 1u;
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i)
		gTier.boundBloomSceneView[i] = VK_NULL_HANDLE;
	for(uint32 m = 0; m < kBloomMipCount; ++m){
		if(gTier.bloomUpFb[m]){
			vkDestroyFramebuffer(gvk.device, gTier.bloomUpFb[m], nil);
			gTier.bloomUpFb[m] = VK_NULL_HANDLE;
		}
		destroyImageSlot(gTier.bloomMips[m]);
		if(!createArrayImage(gTier.bloomMips[m], mw, mh, VK_FORMAT_R16G16B16A16_SFLOAT,
		                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		                     gTier.bloomDownPass)){
			gTier.bloomFailed = 1;
			return 0;
		}
		VkFramebufferCreateInfo ufi = {};
		ufi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		ufi.renderPass = gTier.bloomUpPass;
		ufi.attachmentCount = 1;
		ufi.pAttachments = &gTier.bloomMips[m].view;
		ufi.width = mw;
		ufi.height = mh;
		ufi.layers = 1;
		if(vkCreateFramebuffer(gvk.device, &ufi, nil, &gTier.bloomUpFb[m]) != VK_SUCCESS){
			gTier.bloomFailed = 1;
			return 0;
		}
		updateOneTexSet(gTier.bloomMipSet[m], gTier.linearSampler, gTier.bloomMips[m].view);
		mw = mw > 2 ? (mw / 2u) : 1u;
		mh = mh > 2 ? (mh / 2u) : 1u;
	}
	gTier.bloomSrcW = srcW;
	gTier.bloomSrcH = srcH;
	gTier.bloomReady = 1;
	VKLOG("PCVR 5-mip Dual-Filter Kawase HDR bloom ready (%ux%u base)",
	      gTier.bloomMips[0].width, gTier.bloomMips[0].height);
	return 1;
}

} // namespace

bool32
initPostFxTier(void)
{
	if(gTier.fallbacksReady)
		return 1;
	if(gvk.device == VK_NULL_HANDLE)
		return 0;

	VkSamplerCreateInfo si = {};
	si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	si.magFilter = VK_FILTER_LINEAR;
	si.minFilter = VK_FILTER_LINEAR;
	si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	if(vkCreateSampler(gvk.device, &si, nil, &gTier.linearSampler) != VK_SUCCESS)
		return 0;

	si.magFilter = VK_FILTER_NEAREST;
	si.minFilter = VK_FILTER_NEAREST;
	if(vkCreateSampler(gvk.device, &si, nil, &gTier.nearestSampler) != VK_SUCCESS)
		return 0;

	const VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	if(!createArrayImage(gTier.blackFallback, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, usage, VK_NULL_HANDLE) ||
	   !createArrayImage(gTier.whiteFallback, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, usage, VK_NULL_HANDLE))
		return 0;

	VkCommandBuffer cmd = beginOneShot();
	if(cmd != VK_NULL_HANDLE){
		const uint32 layers = gvk.viewCount > 0 ? gvk.viewCount : 1u;
		auto clearSlot = [&](VkImage img, float32 r, float32 g, float32 b, float32 a) {
			VkImageMemoryBarrier b1 = {};
			b1.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			b1.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			b1.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			b1.srcQueueFamilyIndex = b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b1.image = img;
			b1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers };
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
			                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nil, 0, nil, 1, &b1);
			VkClearColorValue cv = {};
			cv.float32[0] = r; cv.float32[1] = g; cv.float32[2] = b; cv.float32[3] = a;
			VkImageSubresourceRange sr = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers };
			vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cv, 1, &sr);
			VkImageMemoryBarrier b2 = b1;
			b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
			                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nil, 0, nil, 1, &b2);
		};
		clearSlot(gTier.blackFallback.image, 0.0f, 0.0f, 0.0f, 1.0f);
		clearSlot(gTier.whiteFallback.image, 1.0f, 1.0f, 1.0f, 1.0f);
		endOneShot(cmd);
	}
	gTier.fallbacksReady = 1;
	return 1;
}

void
destroyPostFxTier(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; ++i)
			destroyImageSlot(gTier.halfDepth[i]);
		destroyImageSlot(gTier.gtaoRaw);
		destroyImageSlot(gTier.gtaoBlur);
		for(uint32 m = 0; m < kBloomMipCount; ++m){
			if(gTier.bloomUpFb[m]) vkDestroyFramebuffer(gvk.device, gTier.bloomUpFb[m], nil);
			destroyImageSlot(gTier.bloomMips[m]);
		}
		destroyImageSlot(gTier.blackFallback);
		destroyImageSlot(gTier.whiteFallback);

		if(gTier.depthResolvePipe)     vkDestroyPipeline(gvk.device, gTier.depthResolvePipe, nil);
		if(gTier.depthResolveMsaaPipe) vkDestroyPipeline(gvk.device, gTier.depthResolveMsaaPipe, nil);
		if(gTier.depthResolveLayout)   vkDestroyPipelineLayout(gvk.device, gTier.depthResolveLayout, nil);
		if(gTier.depthResolvePass)     vkDestroyRenderPass(gvk.device, gTier.depthResolvePass, nil);

		if(gTier.gtaoPipe)       vkDestroyPipeline(gvk.device, gTier.gtaoPipe, nil);
		if(gTier.gtaoBlurPipe)   vkDestroyPipeline(gvk.device, gTier.gtaoBlurPipe, nil);
		if(gTier.gtaoLayout)     vkDestroyPipelineLayout(gvk.device, gTier.gtaoLayout, nil);
		if(gTier.gtaoBlurLayout) vkDestroyPipelineLayout(gvk.device, gTier.gtaoBlurLayout, nil);
		if(gTier.gtaoPass)       vkDestroyRenderPass(gvk.device, gTier.gtaoPass, nil);

		if(gTier.bloomDownPipe) vkDestroyPipeline(gvk.device, gTier.bloomDownPipe, nil);
		if(gTier.bloomUpPipe)   vkDestroyPipeline(gvk.device, gTier.bloomUpPipe, nil);
		if(gTier.bloomLayout)   vkDestroyPipelineLayout(gvk.device, gTier.bloomLayout, nil);
		if(gTier.bloomDownPass) vkDestroyRenderPass(gvk.device, gTier.bloomDownPass, nil);
		if(gTier.bloomUpPass)   vkDestroyRenderPass(gvk.device, gTier.bloomUpPass, nil);

		if(gTier.descPool)       vkDestroyDescriptorPool(gvk.device, gTier.descPool, nil);
		if(gTier.oneTexLayout)   vkDestroyDescriptorSetLayout(gvk.device, gTier.oneTexLayout, nil);
		if(gTier.twoTexLayout)   vkDestroyDescriptorSetLayout(gvk.device, gTier.twoTexLayout, nil);
		if(gTier.linearSampler)  vkDestroySampler(gvk.device, gTier.linearSampler, nil);
		if(gTier.nearestSampler) vkDestroySampler(gvk.device, gTier.nearestSampler, nil);
	}
	gTier = {};
}

void
resetPostFxTierFrameState(void)
{
	gTier.gtaoRecordedThisFrame = 0;
	gTier.bloomRecordedThisFrame = 0;
}

void
preparePostFxTierForFrame(uint32 frameIndex,
                          bool32 needHalfDepth,
                          bool32 needGtao,
                          bool32 needBloom,
                          VkImageView sceneDepthView,
                          VkImageView sceneColourView)
{
	if(!gTier.fallbacksReady || gvk.sceneWidth < 8 || gvk.sceneHeight < 8)
		return;
	const uint32 idx = frameIndex % NUM_FRAME_CONTEXTS;
	if(needHalfDepth && sceneDepthView != VK_NULL_HANDLE){
		if(ensureDepthTierResources(gvk.sceneWidth, gvk.sceneHeight)){
			if(gTier.boundDepthSrcView[idx] != sceneDepthView){
				updateOneTexSet(gTier.depthSrcSet[idx], gTier.nearestSampler, sceneDepthView,
				                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
				gTier.boundDepthSrcView[idx] = sceneDepthView;
			}
			if(needGtao){
				const ImageSlot &hd = gTier.halfDepth[idx];
				if(ensureGtaoResources(hd.width, hd.height)){
					if(gTier.boundGtaoInputView[idx] != hd.view){
						updateOneTexSet(gTier.gtaoInputSet[idx], gTier.nearestSampler, hd.view);
						gTier.boundGtaoInputView[idx] = hd.view;
					}
					if(gTier.boundGtaoBlurRawView[idx] != gTier.gtaoRaw.view ||
					   gTier.boundGtaoBlurDepthView[idx] != hd.view){
						VkDescriptorImageInfo imgs[2] = {
							{ gTier.linearSampler, gTier.gtaoRaw.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
							{ gTier.nearestSampler, hd.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
						};
						VkWriteDescriptorSet writes[2] = {};
						for(uint32 i = 0; i < 2; ++i){
							writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
							writes[i].dstSet = gTier.gtaoBlurSet[idx];
							writes[i].dstBinding = i;
							writes[i].descriptorCount = 1;
							writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
							writes[i].pImageInfo = &imgs[i];
						}
						vkUpdateDescriptorSets(gvk.device, 2, writes, 0, nil);
						gTier.boundGtaoBlurRawView[idx] = gTier.gtaoRaw.view;
						gTier.boundGtaoBlurDepthView[idx] = hd.view;
					}
				}
			}
		}
	}
	if(needBloom && sceneColourView != VK_NULL_HANDLE){
		if(ensureBloomResources(gvk.sceneWidth, gvk.sceneHeight)){
			if(gTier.boundBloomSceneView[idx] != sceneColourView){
				updateOneTexSet(gTier.bloomSceneSet[idx], gTier.linearSampler, sceneColourView);
				gTier.boundBloomSceneView[idx] = sceneColourView;
			}
		}
	}
}

VkImageView getBloomFallbackView(void)    { return gTier.blackFallback.view; }
VkImageView getGtaoFallbackView(void)     { return gTier.whiteFallback.view; }
VkImageView getEnvDepthFallbackView(void) { return gTier.whiteFallback.view; }

VkImageView
getPreviousHalfDepthView(uint32 prevFrameIndex, bool32 *validOut)
{
	const uint32 idx = prevFrameIndex % NUM_FRAME_CONTEXTS;
	if(gTier.depthTierReady && gTier.halfDepthValid[idx] &&
	   gTier.halfDepth[idx].view != VK_NULL_HANDLE){
		if(validOut) *validOut = 1;
		return gTier.halfDepth[idx].view;
	}
	if(validOut) *validOut = 0;
	return gTier.whiteFallback.view;
}

bool32
recordHalfDepthResolve(VkCommandBuffer cmd, uint32 frameIndex,
                       VkImageView sceneDepthView, bool32 isMsaa,
                       uint32 srcWidth, uint32 srcHeight)
{
	const uint32 idx = frameIndex % NUM_FRAME_CONTEXTS;
	gTier.halfDepthValid[idx] = 0;
	if(!gTier.fallbacksReady || !gTier.depthTierReady ||
	   sceneDepthView == VK_NULL_HANDLE ||
	   gTier.boundDepthSrcView[idx] != sceneDepthView ||
	   srcWidth < 4 || srcHeight < 4)
		return 0;

	const ImageSlot &dst = gTier.halfDepth[idx];
	if(dst.fb == VK_NULL_HANDLE)
		return 0;
	const uint32 clampedW = srcWidth <= gvk.sceneWidth ? srcWidth : gvk.sceneWidth;
	const uint32 clampedH = srcHeight <= gvk.sceneHeight ? srcHeight : gvk.sceneHeight;
	VkRenderPassBeginInfo rp = {};
	rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	rp.renderPass = gTier.depthResolvePass;
	rp.framebuffer = dst.fb;
	rp.renderArea.extent = { dst.width, dst.height };
	vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

	VkViewport vp = { 0.0f, 0.0f, (float32)dst.width, (float32)dst.height, 0.0f, 1.0f };
	VkRect2D sc = { { 0, 0 }, { dst.width, dst.height } };
	vkCmdSetViewport(cmd, 0, 1, &vp);
	vkCmdSetScissor(cmd, 0, 1, &sc);
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                  isMsaa ? gTier.depthResolveMsaaPipe : gTier.depthResolvePipe);
	vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        gTier.depthResolveLayout, 0, 1, &gTier.depthSrcSet[idx], 0, nil);
	const float32 push[4] = {
		1.0f / (float32)dst.width, 1.0f / (float32)dst.height,
		(float32)clampedW, (float32)clampedH
	};
	vkCmdPushConstants(cmd, gTier.depthResolveLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
	                   0, sizeof(push), push);
	vkCmdDraw(cmd, 3, 1, 0, 0);
	vkCmdEndRenderPass(cmd);

	gTier.halfDepthValid[idx] = 1;
	return 1;
}

bool32
recordGtaoPasses(VkCommandBuffer cmd, uint32 frameIndex,
                 const float32 eyeTanLrtb[2][4])
{
	gTier.gtaoRecordedThisFrame = 0;
	const uint32 idx = frameIndex % NUM_FRAME_CONTEXTS;
	if(!gTier.depthTierReady || !gTier.halfDepthValid[idx] || !gTier.gtaoReady)
		return 0;
	const ImageSlot &hd = gTier.halfDepth[idx];
	if(gTier.gtaoRaw.fb == VK_NULL_HANDLE || gTier.gtaoBlur.fb == VK_NULL_HANDLE ||
	   gTier.boundGtaoInputView[idx] != hd.view ||
	   gTier.boundGtaoBlurRawView[idx] != gTier.gtaoRaw.view ||
	   gTier.boundGtaoBlurDepthView[idx] != hd.view)
		return 0;

	GtaoPushData gtaoPush = {};
	gtaoPush.params[0] = 1.0f / (float32)hd.width;
	gtaoPush.params[1] = 1.0f / (float32)hd.height;
	gtaoPush.params[2] = 0.85f; // world-space AO sampling radius in meters
	gtaoPush.params[3] = 0.1f;

	const float32 nearZ = 0.1f;
	const float32 farZ = 10000.0f;
	const float32 p22 = -farZ / (farZ - nearZ);
	const float32 p32 = -(farZ * nearZ) / (farZ - nearZ);
	for(int eye = 0; eye < 2; ++eye){
		float32 tl = -1.0f, tr = 1.0f, tu = 1.0f, td = -1.0f;
		if(eyeTanLrtb && (eyeTanLrtb[eye][1] - eyeTanLrtb[eye][0]) > 0.05f &&
		   (eyeTanLrtb[eye][2] - eyeTanLrtb[eye][3]) > 0.05f){
			tl = eyeTanLrtb[eye][0];
			tr = eyeTanLrtb[eye][1];
			tu = eyeTanLrtb[eye][2];
			td = eyeTanLrtb[eye][3];
		}
		gtaoPush.projScaleOffset[eye][0] = 0.5f * (tr - tl);
		gtaoPush.projScaleOffset[eye][1] = -0.5f * (tu - td);
		gtaoPush.projScaleOffset[eye][2] = 0.5f * (tr + tl);
		gtaoPush.projScaleOffset[eye][3] = 0.5f * (tu + td);
		gtaoPush.depthUnproj[eye][0] = p22;
		gtaoPush.depthUnproj[eye][1] = p32;
		gtaoPush.depthUnproj[eye][2] = 0.0f;
		gtaoPush.depthUnproj[eye][3] = 0.0f;
	}

	VkViewport vp = { 0.0f, 0.0f, (float32)hd.width, (float32)hd.height, 0.0f, 1.0f };
	VkRect2D sc = { { 0, 0 }, { hd.width, hd.height } };

	// Pass 1: Horizon-based GTAO -> gtaoRaw
	{
		VkRenderPassBeginInfo rp = {};
		rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		rp.renderPass = gTier.gtaoPass;
		rp.framebuffer = gTier.gtaoRaw.fb;
		rp.renderArea.extent = { hd.width, hd.height };
		vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
		vkCmdSetViewport(cmd, 0, 1, &vp);
		vkCmdSetScissor(cmd, 0, 1, &sc);
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gTier.gtaoPipe);
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        gTier.gtaoLayout, 0, 1, &gTier.gtaoInputSet[idx], 0, nil);
		vkCmdPushConstants(cmd, gTier.gtaoLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
		                   0, sizeof(gtaoPush), &gtaoPush);
		vkCmdDraw(cmd, 3, 1, 0, 0);
		vkCmdEndRenderPass(cmd);
	}
	// Pass 2: Bilateral depth-aware blur -> gtaoBlur
	{
		VkRenderPassBeginInfo rp = {};
		rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		rp.renderPass = gTier.gtaoPass;
		rp.framebuffer = gTier.gtaoBlur.fb;
		rp.renderArea.extent = { hd.width, hd.height };
		vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
		vkCmdSetViewport(cmd, 0, 1, &vp);
		vkCmdSetScissor(cmd, 0, 1, &sc);
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gTier.gtaoBlurPipe);
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        gTier.gtaoBlurLayout, 0, 1, &gTier.gtaoBlurSet[idx], 0, nil);
		const float32 blurPush[4] = { 1.0f / (float32)hd.width, 1.0f / (float32)hd.height, 0.0f, 0.0f };
		vkCmdPushConstants(cmd, gTier.gtaoBlurLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
		                   0, sizeof(blurPush), blurPush);
		vkCmdDraw(cmd, 3, 1, 0, 0);
		vkCmdEndRenderPass(cmd);
	}

	gTier.gtaoRecordedThisFrame = 1;
	return 1;
}

bool32
recordBloomPyramid(VkCommandBuffer cmd, uint32 frameIndex,
                   VkImageView sceneColourView,
                   uint32 srcWidth, uint32 srcHeight)
{
	gTier.bloomRecordedThisFrame = 0;
	const uint32 idx = frameIndex % NUM_FRAME_CONTEXTS;
	if(!gTier.fallbacksReady || !gTier.bloomReady ||
	   sceneColourView == VK_NULL_HANDLE ||
	   gTier.boundBloomSceneView[idx] != sceneColourView ||
	   srcWidth < 8 || srcHeight < 8)
		return 0;

	// Downsample 5 mips (mip 0 applies Karis average + soft-knee threshold).
	uint32 prevW = gvk.sceneWidth, prevH = gvk.sceneHeight;
	for(uint32 m = 0; m < kBloomMipCount; ++m){
		const ImageSlot &dst = gTier.bloomMips[m];
		VkRenderPassBeginInfo rp = {};
		rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		rp.renderPass = gTier.bloomDownPass;
		rp.framebuffer = dst.fb;
		rp.renderArea.extent = { dst.width, dst.height };
		vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

		VkViewport vp = { 0.0f, 0.0f, (float32)dst.width, (float32)dst.height, 0.0f, 1.0f };
		VkRect2D sc = { { 0, 0 }, { dst.width, dst.height } };
		vkCmdSetViewport(cmd, 0, 1, &vp);
		vkCmdSetScissor(cmd, 0, 1, &sc);
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gTier.bloomDownPipe);
		VkDescriptorSet srcSet = (m == 0) ? gTier.bloomSceneSet[idx] : gTier.bloomMipSet[m - 1];
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        gTier.bloomLayout, 0, 1, &srcSet, 0, nil);
		const float32 push[4] = {
			1.0f / (float32)prevW, 1.0f / (float32)prevH,
			1.05f, // HDR threshold above SDR diffuse white
			(m == 0) ? 1.0f : 0.0f
		};
		vkCmdPushConstants(cmd, gTier.bloomLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
		                   0, sizeof(push), push);
		vkCmdDraw(cmd, 3, 1, 0, 0);
		vkCmdEndRenderPass(cmd);
		prevW = dst.width;
		prevH = dst.height;
	}

	// Additive tent upsample mip 4 -> 3 -> 2 -> 1 -> 0.
	for(int m = (int)kBloomMipCount - 2; m >= 0; --m){
		const ImageSlot &dst = gTier.bloomMips[m];
		VkRenderPassBeginInfo rp = {};
		rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
		rp.renderPass = gTier.bloomUpPass;
		rp.framebuffer = gTier.bloomUpFb[m];
		rp.renderArea.extent = { dst.width, dst.height };
		vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

		VkViewport vp = { 0.0f, 0.0f, (float32)dst.width, (float32)dst.height, 0.0f, 1.0f };
		VkRect2D sc = { { 0, 0 }, { dst.width, dst.height } };
		vkCmdSetViewport(cmd, 0, 1, &vp);
		vkCmdSetScissor(cmd, 0, 1, &sc);
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gTier.bloomUpPipe);
		VkDescriptorSet srcSet = gTier.bloomMipSet[m + 1];
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        gTier.bloomLayout, 0, 1, &srcSet, 0, nil);
		const float32 push[4] = {
			1.0f / (float32)dst.width, 1.0f / (float32)dst.height,
			1.25f, 0.55f // per-mip decay prevents 5x milky buildup
		};
		vkCmdPushConstants(cmd, gTier.bloomLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
		                   0, sizeof(push), push);
		vkCmdDraw(cmd, 3, 1, 0, 0);
		vkCmdEndRenderPass(cmd);
	}

	gTier.bloomRecordedThisFrame = 1;
	return 1;
}

VkImageView
getActiveBloomView(void)
{
	if(gTier.bloomReady && gTier.bloomRecordedThisFrame && gTier.bloomMips[0].view != VK_NULL_HANDLE)
		return gTier.bloomMips[0].view;
	return gTier.blackFallback.view;
}

VkImageView
getActiveGtaoView(void)
{
	if(gTier.gtaoReady && gTier.gtaoRecordedThisFrame && gTier.gtaoBlur.view != VK_NULL_HANDLE)
		return gTier.gtaoBlur.view;
	return gTier.whiteFallback.view;
}

} // namespace vulkan
} // namespace rw
#endif
