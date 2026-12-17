#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>
#include <algorithm>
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
#include "vkdevice_internal.h"
#include "DebugVisualization.h"
#include "PhysicalScopeMath.h"
#include "VehicleMirrorProjection.h"

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

namespace rw {
namespace vulkan {
static bool32 gScopeWanted, gScopeCapture, gScopeFrameValid;
static bool32 gPdaCameraWanted, gPdaCameraCapture, gPdaCameraFrameValid;
static bool32 gPdaCameraCullPoseValid, gPdaCameraCullProjValid, gPdaCameraCullProjDirty;
static float32 gPdaCameraPosition[3], gPdaCameraRight[3], gPdaCameraUp[3], gPdaCameraForward[3];
static float32 gPdaCameraFov = 1.0f, gPdaCameraAspect = 16.0f / 9.0f;
static float32 gPdaCameraCullProj[16];
static float32 gPdaCameraCullPlanes[5][4];
static bool32 gMirrorCollect, gMirrorHands;
static uint32 gMirrorFrame;
static constexpr int32 PdaCameraTargetIndex = WRIST_PANEL_COUNT+1;
static constexpr int32 MirrorTargetStart = WRIST_PANEL_COUNT+2;
static constexpr int32 PanelTargetCount = MirrorTargetStart+VEHICLE_MIRROR_COUNT*VEHICLE_MIRROR_RESOLUTION_COUNT;
static struct MirrorHistory {
	uint32 seen, updated;
	int32 target;
	bool32 ready;
} gMirrorHistory[VEHICLE_MIRROR_COUNT];
static struct MirrorView {
	bool32 valid, refresh;
	int32 target;
	float32 projection[16];
	float32 cullPlanes[6][4];
	float32 virtualEye[3];
	float32 direction[3];
} gMirrorViews[VEHICLE_MIRROR_COUNT];
bool32 physicalScopeCaptureActive(void){return gScopeCapture || gMirrorCollect || gPdaCameraCapture;}
bool32 fullSceneAuxiliaryCaptureActive(void){return gScopeCapture || gPdaCameraCapture;}

static int32 gScopeDrawRole;

bool32 auxiliaryCaptureNeedsAtomic(Atomic *atomic)
{
	if(gvk.wristPanelOffscreen || gvk.sunShadowOnlyPass || gScopeDrawRole == 1)
		return 0;
	if(gScopeDrawRole == AUXILIARY_DRAW_MIRROR_HAND)
		return (gMirrorHands || gPdaCameraCapture) ? 1 : 0;
	if(gScopeDrawRole == AUXILIARY_DRAW_VR_WEAPON)
		return gPdaCameraCapture ? 1 : 0;
	if(gScopeDrawRole == AUXILIARY_DRAW_PDA_ONLY)
		return 1;
	if(gScopeCapture || gPdaCameraCapture)
		return 1;
	if(!gMirrorCollect)
		return 0;
	if(atomic == nil)
		return 1;
	const Sphere *sphere = atomic->getWorldBoundingSphere();
	if(!sphere || sphere->radius <= 0.0f)
		return 1;
	float32 playSphere[4] = {0.0f, 0.0f, 0.0f, sphere->radius};
	for(int i = 0; i < 3; i++)
		playSphere[i] = gvk.worldToPlay[i]*sphere->center.x +
			gvk.worldToPlay[4+i]*sphere->center.y +
			gvk.worldToPlay[8+i]*sphere->center.z +
			gvk.worldToPlay[12+i];
	for(const auto &view : gMirrorViews)
		if(view.valid && view.refresh && VehicleMirrorProjection::sphereVisiblePlanes(view.cullPlanes, playSphere))
			return 1;
	return 0;
}

void beginVehicleMirrors(bool32 resetHistory)
{
	gMirrorCollect = gMirrorHands = 0;
	if(resetHistory) memset(gMirrorHistory, 0, sizeof(gMirrorHistory));
	for(auto &view : gMirrorViews) view.valid = 0;
}

void endVehicleMirrorCapture(void) { gMirrorCollect = 0; }

static bool32 ensurePdaCameraCullProjection(void)
{
	if(!gPdaCameraCapture || !gPdaCameraCullPoseValid) return 0;
	if(gPdaCameraCullProjDirty || !gPdaCameraCullProjValid){
		float32 cullPos[3] = {
			gPdaCameraPosition[0] - gPdaCameraForward[0] * 0.5f,
			gPdaCameraPosition[1] - gPdaCameraForward[1] * 0.5f,
			gPdaCameraPosition[2] - gPdaCameraForward[2] * 0.5f
		};
		const float32 cullFov = fminf(gPdaCameraFov + 0.35f, 2.40f);
		gPdaCameraCullProjValid = PhysicalScopeMath::projection(
			gPdaCameraCullProj, gvk.worldToPlay,
			cullPos, gPdaCameraRight, gPdaCameraUp, gPdaCameraForward,
			cullFov, gPdaCameraAspect);
		if(gPdaCameraCullProjValid)
			PhysicalScopeMath::extractPlanes(gPdaCameraCullProj, gPdaCameraCullPlanes);
		gPdaCameraCullProjDirty = 0;
	}
	return gPdaCameraCullProjValid;
}

bool32 isVehicleMirrorWorldSphereVisible(const float32 centre[3], float32 radius)
{
	const bool32 checkMirrors = gMirrorCollect != 0;
	const bool32 checkPda = gPdaCameraCapture && ensurePdaCameraCullProjection();
	if(!checkMirrors && !checkPda) return 0;
	float32 sphere[4] = {0.0f, 0.0f, 0.0f, radius};
	for(int i = 0; i < 3; i++)
		sphere[i] = gvk.worldToPlay[i]*centre[0] + gvk.worldToPlay[4+i]*centre[1] +
			gvk.worldToPlay[8+i]*centre[2] + gvk.worldToPlay[12+i];
	if(checkMirrors){
		for(const auto &view : gMirrorViews)
			if(view.valid && view.refresh && VehicleMirrorProjection::sphereVisiblePlanes(view.cullPlanes, sphere)) return 1;
	}
	if(checkPda){
		float32 pdaSphere[4] = {
			sphere[0], sphere[1], sphere[2], fmaxf(0.0f, radius) + 1.5f
		};
		if(PhysicalScopeMath::sphereVisiblePlanes(gPdaCameraCullPlanes, pdaSphere)) return 1;
	}
	return 0;
}
static float32 gScopePosition[3], gScopeRight[3], gScopeUp[3], gScopeForward[3];
static float32 gScopeFov, gScopeAspect;
struct ScopeDraw {
	VkPipeline pipeline;
	VkDescriptorSet texture;
	PushConstants push;
	VkBuffer vertices, indices;
	VkDeviceSize vertexOffset, attribOffset, indexOffset;
	uint32 count, first, boneOffset;
	bool32 skinned;
	float32 bounds[4]; // play-space sphere; negative radius = immediate geometry
	VkDescriptorSet neoTextures[2];
	bool32 excludePda;
};
static std::vector<ScopeDraw> gScopeWorldDraws, gScopeLensDraws, gMirrorHandDraws, gPdaWeaponDraws;

void setPhysicalScopeWanted(bool32 wanted) { gScopeWanted = wanted; }
int32 setPhysicalScopeDrawRole(int32 role)
{
	const int32 previous = gScopeDrawRole;
	gScopeDrawRole = role;
	return previous;
}

int32 getPhysicalScopeDrawRole(void)
{
	return gScopeDrawRole;
}
void setPhysicalScopeFrame(const float32 position[3], const float32 right[3],
    const float32 up[3], const float32 forward[3], float32 verticalFov, float32 aspect)
{
	if(!gScopeCapture) return;
	memcpy(gScopePosition, position, sizeof(gScopePosition));
	memcpy(gScopeRight, right, sizeof(gScopeRight));
	memcpy(gScopeUp, up, sizeof(gScopeUp));
	memcpy(gScopeForward, forward, sizeof(gScopeForward));
	gScopeFov = verticalFov;
	gScopeAspect = aspect;
	float32 test[16];
	gScopeFrameValid = PhysicalScopeMath::projection(test, gvk.worldToPlay,
		position, right, up, forward, verticalFov, aspect);
}
bool32 capturePhysicalScopeDraw(VkPipeline pipeline, VkDescriptorSet texture,
    const PushConstants &push, VkBuffer vertices, VkDeviceSize vertexOffset,
    VkBuffer indices, VkDeviceSize indexOffset, uint32 count, uint32 first,
    const uint32 *boneOffset, Atomic *atomic, const VkDescriptorSet *neoTextures,
    VkDeviceSize attribOffset)
{
	const bool32 hand = gScopeDrawRole == AUXILIARY_DRAW_MIRROR_HAND;
	const bool32 weapon = gScopeDrawRole == AUXILIARY_DRAW_VR_WEAPON;
	const bool32 pdaOnly = gScopeDrawRole == AUXILIARY_DRAW_PDA_ONLY;
	const bool32 excludePda = gScopeDrawRole == AUXILIARY_DRAW_EXCLUDE_PDA;
	if(gvk.wristPanelOffscreen || gScopeDrawRole == 1 ||
	   (hand ? !(gMirrorHands || gPdaCameraCapture) :
	    (weapon || pdaOnly) ? !gPdaCameraCapture : !physicalScopeCaptureActive()))
		return pdaOnly;
	if(gScopeDrawRole == 2 && !gScopeFrameValid)
		return 0;
	const bool32 lens = gScopeDrawRole == 2 && gScopeFrameValid;
	ScopeDraw draw = { pipeline, texture, push, vertices, indices,
		vertexOffset, attribOffset, indexOffset, count, first, boneOffset ? *boneOffset : 0,
		boneOffset != nil, {0.0f,0.0f,0.0f,-1.0f}, {VK_NULL_HANDLE, VK_NULL_HANDLE}, excludePda };
	if(neoTextures) memcpy(draw.neoTextures,neoTextures,sizeof(draw.neoTextures));
	if(atomic){
		const Sphere *sphere = atomic->getWorldBoundingSphere();
		if(sphere && sphere->radius > 0.0f){
			for(int i = 0; i < 3; i++)
				draw.bounds[i] = gvk.worldToPlay[i]*sphere->center.x+
					gvk.worldToPlay[4+i]*sphere->center.y+
					gvk.worldToPlay[8+i]*sphere->center.z+gvk.worldToPlay[12+i];
			draw.bounds[3] = sphere->radius;
		}
	}
	if(!hand && !weapon && !pdaOnly && !lens && !gScopeCapture && !gPdaCameraCapture &&
	   gMirrorCollect && draw.bounds[3] >= 0.0f){
		bool32 mirrorVisible = 0;
		for(const auto &view : gMirrorViews){
			if(view.valid && view.refresh && VehicleMirrorProjection::sphereVisiblePlanes(view.cullPlanes, draw.bounds)){
				mirrorVisible = 1;
				break;
			}
		}
		if(!mirrorVisible)
			return 0;
	}
	((weapon || pdaOnly) ? gPdaWeaponDraws : hand ? gMirrorHandDraws : lens ? gScopeLensDraws : gScopeWorldDraws).push_back(draw);
	return lens || pdaOnly;
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Wrist panel targets
//
// Small private colour targets that pieces of the interface render into once
// per frame, before the frame's own multiview pass opens: the minimap on one
// arm, the money/health/armour/wanted readout on the other.
//
// They reuse gvk.renderPass rather than creating a plain single-view one.
// Every cached pipeline was created against that pass and the vertex shaders
// declare ViewIndex, so a second pass would mean a second set of pipelines and
// a driver that has to be trusted with ViewIndex outside multiview. The cost
// of reusing it is the second layer of a very small surface. Layer 0 is
// blitted into the sampled raster once the pass closes.
// ---------------------------------------------------------------------------
static const struct {
	int32 width, height;
} gWristPanelSize[MirrorTargetStart] = {
	{ 256, 256 },	// the map is square
	{ 512, 192 },	// the status readout is a wide strip of small text
	{ 256, 128 },	// the clock is four digits and a colon
	{ 256, 128 },	// the ammo counter is reserve, a dash and a clip
	{ 512, 512 },	// physical scope
	{ 640, 480 }	// LovePad 2001 rear camera viewfinder
};

void getVehicleMirrorResolution(int32 mirror, int32 resolution, int32 &width, int32 &height)
{
	const int32 scale = 1 << std::max(0, std::min(resolution, int32(VEHICLE_MIRROR_RESOLUTION_COUNT-1)));
	width = (mirror == 1 ? 160 : 128)*scale;
	height = 64*scale;
}

static void panelDimensions(int32 index, int32 &width, int32 &height)
{
	if(index >= MirrorTargetStart){
		const int32 slot = index-MirrorTargetStart;
		getVehicleMirrorResolution(slot%VEHICLE_MIRROR_COUNT, slot/VEHICLE_MIRROR_COUNT, width, height);
		return;
	}
	width = gWristPanelSize[index].width;
	height = gWristPanelSize[index].height;
}

static struct WristPanelTarget {
	VkImage colour;
	VkDeviceMemory colourMemory;
	VkImageView colourView;
	VkImage depth;
	VkDeviceMemory depthMemory;
	VkImageView depthView;
	// Third attachment of the scene pass: the resolve target under MSAA, the
	// motion vectors under SGSR. Only the first is ever read back.
	VkImage extra;
	VkDeviceMemory extraMemory;
	VkImageView extraView;
	VkFramebuffer framebuffer;
	// The pass the framebuffer was built for. Render scale, MSAA and SGSR
	// changes all rebuild it, and the targets have to follow.
	VkRenderPass pass;
	Raster *raster;
	bool32 rasterFilled;
	bool32 sourceLayoutValid;
	bool32 directRender;
	bool32 failed;
} gWristPanels[PanelTargetCount];

static bool32
createWristPanelImage(const WristPanelTarget &panel, int32 width, int32 height,
                      VkFormat format, VkSampleCountFlagBits samples,
                      VkImageUsageFlags usage, VkImageAspectFlags aspect,
                      VkImage *imageOut, VkDeviceMemory *memoryOut,
                      VkImageView *viewOut)
{
	(void)panel;
	const bool32 useMono = gvk.monoRenderPass != VK_NULL_HANDLE;
	const uint32 layers = useMono ? 1u : gvk.viewCount;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = format;
	imageInfo.extent.width = (uint32)width;
	imageInfo.extent.height = (uint32)height;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = layers;
	imageInfo.samples = samples;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = usage;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, imageOut) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, *imageOut, &requirements);
	uint32 typeIndex = 0;
	bool32 gotLazy = 0;
	if((usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) != 0){
		const VkMemoryPropertyFlags lazyFlags =
			VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
			VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
		for(uint32 m = 0; m < gvk.memoryProperties.memoryTypeCount; m++){
			if((requirements.memoryTypeBits & (1u << m)) &&
			   (gvk.memoryProperties.memoryTypes[m].propertyFlags & lazyFlags) == lazyFlags){
				typeIndex = m;
				gotLazy = 1;
				break;
			}
		}
	}
	if(!gotLazy &&
	   !findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, memoryOut) != VK_SUCCESS)
		return 0;
	if(vkBindImageMemory(gvk.device, *imageOut, *memoryOut, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = *imageOut;
	viewInfo.viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY :
	                                 VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = format;
	viewInfo.subresourceRange.aspectMask = aspect;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = layers;
	return vkCreateImageView(gvk.device, &viewInfo, nil, viewOut) == VK_SUCCESS;
}

static void
destroyWristPanelTarget(WristPanelTarget &panel)
{
	if(gvk.device == VK_NULL_HANDLE)
		return;
	if(panel.directRender && panel.raster){
		VulkanRaster *native = PLUGINOFFSET(VulkanRaster, panel.raster,
		                                    nativeRasterOffset);
		retireRasterTextureDescriptors(native);
		native->image = VK_NULL_HANDLE;
		native->view = VK_NULL_HANDLE;
		native->memory = VK_NULL_HANDLE;
		native->layout = VK_IMAGE_LAYOUT_UNDEFINED;
	}
	if(panel.framebuffer)
		vkDestroyFramebuffer(gvk.device, panel.framebuffer, nil);
	if(panel.colourView)
		vkDestroyImageView(gvk.device, panel.colourView, nil);
	if(panel.colour)
		vkDestroyImage(gvk.device, panel.colour, nil);
	if(panel.colourMemory)
		vkFreeMemory(gvk.device, panel.colourMemory, nil);
	if(panel.depthView)
		vkDestroyImageView(gvk.device, panel.depthView, nil);
	if(panel.depth)
		vkDestroyImage(gvk.device, panel.depth, nil);
	if(panel.depthMemory)
		vkFreeMemory(gvk.device, panel.depthMemory, nil);
	if(panel.extraView)
		vkDestroyImageView(gvk.device, panel.extraView, nil);
	if(panel.extra)
		vkDestroyImage(gvk.device, panel.extra, nil);
	if(panel.extraMemory)
		vkFreeMemory(gvk.device, panel.extraMemory, nil);
	// The raster is not tied to the render pass and outlives a rebuild.
	Raster *raster = panel.raster;
	const bool32 failed = panel.failed;
	memset(&panel, 0, sizeof(panel));
	panel.raster = raster;
	panel.failed = failed;
}

static bool32
ensureOffscreenTarget(WristPanelTarget &panel, int32 width, int32 height,
                      bool32 createRaster, int32 labelIndex)
{
	const VkRenderPass targetPass =
		gvk.monoRenderPass != VK_NULL_HANDLE ? gvk.monoRenderPass : gvk.renderPass;
	const bool32 useMono = gvk.monoRenderPass != VK_NULL_HANDLE;
	if(panel.pass == targetPass && panel.framebuffer != VK_NULL_HANDLE)
		return 1;
	if(panel.failed || targetPass == VK_NULL_HANDLE || width <= 0 || height <= 0)
		return 0;
	destroyWristPanelTarget(panel);

	const bool32 multisampled = !useMono && gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	const bool32 hasThird = !useMono && (multisampled || gvk.sgsrMode != SGSR_OFF);
	const VkSampleCountFlagBits samples = useMono ? VK_SAMPLE_COUNT_1_BIT : gvk.sceneSamples;
	const bool32 directRender = useMono && createRaster &&
		(gvk.colourFormat == VK_FORMAT_R8G8B8A8_UNORM ||
		 gvk.colourFormat == VK_FORMAT_B8G8R8A8_UNORM);
	VkImageUsageFlags colourUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	if(directRender)
		colourUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
	else if(!multisampled)
		colourUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	bool32 ok = createWristPanelImage(panel, width, height, gvk.colourFormat,
		samples, colourUsage, VK_IMAGE_ASPECT_COLOR_BIT,
		&panel.colour, &panel.colourMemory, &panel.colourView);
	VkImageUsageFlags depthUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	if(useMono)
		depthUsage |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
	else if(gvk.sgsrMode != SGSR_OFF)
		depthUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
	ok = ok && createWristPanelImage(panel, width, height, gvk.depthFormat,
		samples, depthUsage, VK_IMAGE_ASPECT_DEPTH_BIT,
		&panel.depth, &panel.depthMemory, &panel.depthView);
	if(ok && hasThird){
		VkImageUsageFlags extraUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
		if(multisampled)
			extraUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		else
			extraUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
		ok = createWristPanelImage(panel, width, height,
			multisampled ? gvk.colourFormat : gvk.motionFormat,
			VK_SAMPLE_COUNT_1_BIT, extraUsage, VK_IMAGE_ASPECT_COLOR_BIT,
			&panel.extra, &panel.extraMemory, &panel.extraView);
	}
	if(ok){
		const uint32 baseCount = hasThird ? 3u : 2u;
		VkImageView attachments[4] = {
			panel.colourView, panel.depthView, panel.extraView, VK_NULL_HANDLE
		};
		uint32 attachmentCount = baseCount;
		if(!useMono && gvk.fragmentDensityMapEnabled){
			attachments[baseCount] = gFullDensityFdmView;
			attachmentCount = baseCount + 1u;
		}
		VkFramebufferCreateInfo info = {};
		info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		info.renderPass = targetPass;
		info.attachmentCount = attachmentCount;
		info.pAttachments = attachments;
		info.width = (uint32)width;
		info.height = (uint32)height;
		info.layers = 1;	// multiview takes the layers from the view mask
		ok = vkCreateFramebuffer(gvk.device, &info, nil,
			&panel.framebuffer) == VK_SUCCESS;
	}
	if(ok && createRaster){
		if(panel.raster == nil){
			panel.raster = Raster::create(width, height, 32,
				Raster::C8888 | Raster::TEXTURE |
				(directRender ? Raster::DONTALLOCATE : 0));
			ok = panel.raster != nil;
		}
		if(ok && directRender){
			VulkanRaster *native = PLUGINOFFSET(VulkanRaster, panel.raster,
			                                    nativeRasterOffset);
			if(native->image != VK_NULL_HANDLE && native->image != panel.colour){
				// Existing raster from a previous non-direct target: keep using blit path.
				panel.directRender = 0;
			}else{
				native->image = panel.colour;
				native->view = panel.colourView;
				native->memory = VK_NULL_HANDLE;
				native->format = gvk.colourFormat;
				native->numLevels = 1;
				native->hasAlpha = 1;
				native->layout = VK_IMAGE_LAYOUT_UNDEFINED;
				panel.directRender = 1;
			}
		}
	}
	if(!ok){
		VKERR("offscreen target %d could not be created", labelIndex);
		panel.failed = 1;
		destroyWristPanelTarget(panel);
		return 0;
	}
	panel.pass = targetPass;
	return 1;
}

static bool32
ensureWristPanelTarget(int32 index)
{
	int32 width, height;
	panelDimensions(index, width, height);
	return ensureOffscreenTarget(gWristPanels[index], width, height, 1, index);
}

// Moves the finished panel out of the pass target and into the raster the game
// binds as a texture. A blit rather than a copy: the scene format is whatever
// OpenXR handed out, and blit is the operation that converts between formats
// instead of reinterpreting the bits.
static void
copyWristPanelToRaster(WristPanelTarget &panel, VkImage source,
                       int32 width, int32 height)
{
	VulkanRaster *native = PLUGINOFFSET(VulkanRaster, panel.raster,
	                                    nativeRasterOffset);
	if(native->image == VK_NULL_HANDLE)
		return;

	if(panel.directRender){
		VkImageMemoryBarrier barrier = {};
		barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = panel.colour;
		barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		barrier.subresourceRange.levelCount = 1;
		barrier.subresourceRange.layerCount = 1;
		vkCmdPipelineBarrier(gvk.frameCommands,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
			0, 0, nil, 0, nil, 1, &barrier);
		native->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		panel.rasterFilled = 1;
		return;
	}

	VkImageMemoryBarrier barriers[2] = {};
	barriers[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barriers[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	barriers[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barriers[0].image = source;
	barriers[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	barriers[0].subresourceRange.levelCount = 1;
	barriers[0].subresourceRange.layerCount =
		gvk.monoRenderPass != VK_NULL_HANDLE ? 1u : gvk.viewCount;
	barriers[1] = barriers[0];
	barriers[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
	barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	barriers[1].oldLayout = panel.rasterFilled ?
		VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
	barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barriers[1].image = native->image;
	barriers[1].subresourceRange.layerCount = 1;
	vkCmdPipelineBarrier(gvk.frameCommands,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nil, 0, nil, 2, barriers);

	VkImageBlit blit = {};
	blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	blit.srcSubresource.layerCount = 1;
	blit.srcOffsets[1].x = width;
	blit.srcOffsets[1].y = height;
	blit.srcOffsets[1].z = 1;
	blit.dstSubresource = blit.srcSubresource;
	blit.dstOffsets[1] = blit.srcOffsets[1];
	vkCmdBlitImage(gvk.frameCommands, source,
		VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, native->image,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);

	barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	barriers[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barriers[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	barriers[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barriers[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	vkCmdPipelineBarrier(gvk.frameCommands, VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		0, 0, nil, 0, nil, 2, barriers);
	native->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	panel.rasterFilled = 1;
}

static void
replayScopeDraws(const std::vector<ScopeDraw> &draws, const float32 *projection = nil,
                 bool32 mirror = 0, bool32 isPdaCamera = 0)
{
	const VkCommandBuffer cmd = gvk.frameCommands;
	const VkPipelineLayout layout = getPipelineLayout();
	VkPipeline lastPipeline = VK_NULL_HANDLE;
	VkDescriptorSet lastTexture = VK_NULL_HANDLE;
	VkDescriptorSet lastNeo[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
	VkBuffer lastVbo = VK_NULL_HANDLE;
	VkDeviceSize lastVboOffset = 0;
	VkDeviceSize lastAttribOffset = ~VkDeviceSize(0);
	VkBuffer lastIbo = VK_NULL_HANDLE;
	VkDeviceSize lastIboOffset = 0;
	bool32 lastBoneBound = 0;
	uint32 lastBoneOffset = 0;
	float32 cullPlanes[6][4];
	if(projection){
		if(mirror) VehicleMirrorProjection::extractPlanes(projection, cullPlanes);
		else PhysicalScopeMath::extractPlanes(projection, cullPlanes);
	}
	for(const ScopeDraw &draw : draws){
		if(isPdaCamera && draw.excludePda) continue;
		if(projection && draw.bounds[3] >= 0.0f &&
		   !(mirror ? VehicleMirrorProjection::sphereVisiblePlanes(cullPlanes, draw.bounds) :
		     PhysicalScopeMath::sphereVisiblePlanes(cullPlanes, draw.bounds))) continue;
		const VkPipeline drawPipe =
			(gvk.wristPanelOffscreen && gvk.monoRenderPass != VK_NULL_HANDLE) ?
			getMonoPipelineFor(draw.pipeline) : draw.pipeline;
		if(drawPipe == VK_NULL_HANDLE)
			continue;
		if(drawPipe != lastPipeline){
			vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, drawPipe);
			lastPipeline = drawPipe;
		}
		if(draw.texture != lastTexture){
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
				1, 1, &draw.texture, 0, nil);
			lastTexture = draw.texture;
		}
		if(draw.neoTextures[0] && (draw.neoTextures[0] != lastNeo[0] || draw.neoTextures[1] != lastNeo[1])){
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 4, 2, draw.neoTextures, 0, nil);
			lastNeo[0] = draw.neoTextures[0];
			lastNeo[1] = draw.neoTextures[1];
		}
		if(draw.skinned && (!lastBoneBound || draw.boneOffset != lastBoneOffset)){
			VkDescriptorSet bones = getBoneDescriptor();
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
				2, 1, &bones, 1, &draw.boneOffset);
			lastBoneBound = 1;
			lastBoneOffset = draw.boneOffset;
		}
		vkCmdPushConstants(cmd, layout,
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
			0, sizeof(draw.push), &draw.push);
		if(draw.vertices != lastVbo || draw.vertexOffset != lastVboOffset || draw.attribOffset != lastAttribOffset){
			if(draw.attribOffset != 0){
				const VkBuffer buffers[2] = { draw.vertices, draw.vertices };
				const VkDeviceSize offsets[2] = { draw.vertexOffset, draw.attribOffset };
				vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
			}else{
				vkCmdBindVertexBuffers(cmd, 0, 1, &draw.vertices, &draw.vertexOffset);
			}
			lastVbo = draw.vertices;
			lastVboOffset = draw.vertexOffset;
			lastAttribOffset = draw.attribOffset;
		}
		countGpuProfileDraw();
		if(draw.indices){
			if(draw.indices != lastIbo || draw.indexOffset != lastIboOffset){
				vkCmdBindIndexBuffer(cmd, draw.indices, draw.indexOffset, VK_INDEX_TYPE_UINT16);
				lastIbo = draw.indices;
				lastIboOffset = draw.indexOffset;
			}
			vkCmdDrawIndexed(cmd, draw.count, 1, draw.first, 0, 0);
		}else
			vkCmdDraw(cmd, draw.count, 1, draw.first, 0);
	}
}

Raster *getPhysicalScopeRaster(void)
{
	return gScopeCapture && gScopeFrameValid ?
		gWristPanels[WRIST_PANEL_COUNT].raster : nil;
}

static struct PdaCaptureState {
	WristPanelTarget target;
	int32 width = 0, height = 0;
	VkImage readbackImage = VK_NULL_HANDLE;
	VkDeviceMemory readbackMemory = VK_NULL_HANDLE;
	VkBuffer stagingBuffer = VK_NULL_HANDLE;
	VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
	void *stagingMapped = nullptr;
	VkDeviceSize stagingSize = 0;
	bool32 readbackLayoutValid = 0;
	bool32 pending = 0;
	bool32 inFlight = 0;
	uint32 frameIndex = 0;
	uint64 submitSerial = 0;
	int32 reqWidth = 0, reqHeight = 0;
} gPdaCapture;

static void
destroyPdaCaptureResources(void)
{
	if(gvk.device == VK_NULL_HANDLE)
		return;
	destroyWristPanelTarget(gPdaCapture.target);
	if(gPdaCapture.readbackImage)
		vkDestroyImage(gvk.device, gPdaCapture.readbackImage, nil);
	if(gPdaCapture.readbackMemory)
		vkFreeMemory(gvk.device, gPdaCapture.readbackMemory, nil);
	if(gPdaCapture.stagingMapped)
		vkUnmapMemory(gvk.device, gPdaCapture.stagingMemory);
	if(gPdaCapture.stagingBuffer)
		vkDestroyBuffer(gvk.device, gPdaCapture.stagingBuffer, nil);
	if(gPdaCapture.stagingMemory)
		vkFreeMemory(gvk.device, gPdaCapture.stagingMemory, nil);
	gPdaCapture = {};
}

static bool32
ensurePdaCaptureTarget(int32 width, int32 height)
{
	const VkRenderPass targetPass =
		gvk.monoRenderPass != VK_NULL_HANDLE ? gvk.monoRenderPass : gvk.renderPass;
	if(width <= 0 || height <= 0 || targetPass == VK_NULL_HANDLE)
		return 0;
	if(gPdaCapture.width == width && gPdaCapture.height == height &&
	   gPdaCapture.target.pass == targetPass &&
	   gPdaCapture.target.framebuffer != VK_NULL_HANDLE &&
	   gPdaCapture.readbackImage != VK_NULL_HANDLE &&
	   gPdaCapture.stagingBuffer != VK_NULL_HANDLE)
		return 1;

	const bool32 pending = gPdaCapture.pending;
	const int32 reqW = gPdaCapture.reqWidth;
	const int32 reqH = gPdaCapture.reqHeight;
	destroyPdaCaptureResources();
	gPdaCapture.pending = pending;
	gPdaCapture.reqWidth = reqW;
	gPdaCapture.reqHeight = reqH;

	if(!ensureOffscreenTarget(gPdaCapture.target, width, height, 0, -1))
		return 0;

	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
	imageInfo.extent.width = (uint32)width;
	imageInfo.extent.height = (uint32)height;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 1;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &gPdaCapture.readbackImage) != VK_SUCCESS){
		destroyPdaCaptureResources();
		return 0;
	}
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(gvk.device, gPdaCapture.readbackImage, &req);
	uint32 memType = 0;
	if(!findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &memType)){
		destroyPdaCaptureResources();
		return 0;
	}
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = req.size;
	allocInfo.memoryTypeIndex = memType;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gPdaCapture.readbackMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gPdaCapture.readbackImage, gPdaCapture.readbackMemory, 0) != VK_SUCCESS){
		destroyPdaCaptureResources();
		return 0;
	}

	const VkDeviceSize byteSize = (VkDeviceSize)width * (VkDeviceSize)height * 4u;
	if(!createBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &gPdaCapture.stagingBuffer, &gPdaCapture.stagingMemory, nil) ||
	   vkMapMemory(gvk.device, gPdaCapture.stagingMemory, 0, byteSize, 0, &gPdaCapture.stagingMapped) != VK_SUCCESS){
		destroyPdaCaptureResources();
		return 0;
	}
	gPdaCapture.stagingSize = byteSize;
	gPdaCapture.width = width;
	gPdaCapture.height = height;
	return 1;
}

static VkImage
renderOffscreenPass(WristPanelTarget &panel, int32 width, int32 height,
                    int32 panelIndex, VkDescriptorSet scopeScene,
                    const float32 *scopeProjection, bool32 mirror,
                    bool32 includePdaFirstPerson = 0)
{
	const bool32 useMono = gvk.monoRenderPass != VK_NULL_HANDLE;
	const bool32 multisampled = !useMono && gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	const uint32 layers = useMono ? 1u : gvk.viewCount;
	VkImage source = multisampled ? panel.extra : panel.colour;
	if(panel.directRender){
		VkImageMemoryBarrier barrier = {};
		barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		barrier.srcAccessMask = panel.rasterFilled ? VK_ACCESS_SHADER_READ_BIT : 0;
		barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		barrier.oldLayout = panel.rasterFilled ?
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
		barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = panel.colour;
		barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		barrier.subresourceRange.levelCount = 1;
		barrier.subresourceRange.layerCount = 1;
		vkCmdPipelineBarrier(gvk.frameCommands,
			panel.rasterFilled ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT :
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			0, 0, nil, 0, nil, 1, &barrier);
		panel.sourceLayoutValid = 1;
	}else if(!panel.sourceLayoutValid){
		VkImageMemoryBarrier barrier = {};
		barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		barrier.image = source;
		barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		barrier.subresourceRange.levelCount = 1;
		barrier.subresourceRange.layerCount = layers;
		vkCmdPipelineBarrier(gvk.frameCommands,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			0, 0, nil, 0, nil, 1, &barrier);
		panel.sourceLayoutValid = 1;
	}

	VkClearValue clears[3];
	memset(clears, 0, sizeof(clears));
	if(scopeScene){
		for(int i = 0; i < 3; i++)
			clears[0].color.float32[i] = (!DebugVisualization::Show(DebugVisualization::Sky) || DebugVisualization::IsOverdraw()) ? 0.0f : gvk.clearColour[i];
		clears[0].color.float32[3] = 1.0f;
	}
	clears[1].depthStencil.depth = 1.0f;
	VkRenderPassBeginInfo passInfo = {};
	passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	passInfo.renderPass = useMono ? gvk.monoRenderPass : gvk.renderPass;
	passInfo.framebuffer = panel.framebuffer;
	passInfo.renderArea.extent.width = (uint32)width;
	passInfo.renderArea.extent.height = (uint32)height;
	passInfo.clearValueCount =
		(!useMono && (multisampled || gvk.sgsrMode != SGSR_OFF)) ? 3 : 2;
	passInfo.pClearValues = clears;
	vkCmdBeginRenderPass(gvk.frameCommands, &passInfo,
	                     VK_SUBPASS_CONTENTS_INLINE);
	invalidateCommandBindCache();

	VkDescriptorSet sceneSet = scopeScene ? scopeScene : getSceneDescriptor();
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        getPipelineLayout(), 0, 1, &sceneSet, 0, nil);
	VkViewport viewport = {};
	viewport.width = (float32)width;
	viewport.height = (float32)height;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent.width = (uint32)width;
	scissor.extent.height = (uint32)height;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);

	gvk.wristPanelOffscreen = 1;
	if(scopeScene){
		rebindEnvironmentDescriptor(gvk.frameCommands);
		replayScopeDraws(gScopeWorldDraws, scopeProjection, mirror, includePdaFirstPerson);
		if(mirror || includePdaFirstPerson) replayScopeDraws(gMirrorHandDraws, scopeProjection, mirror, includePdaFirstPerson);
		if(includePdaFirstPerson) replayScopeDraws(gPdaWeaponDraws, scopeProjection, 0, 1);
	}else if(panelIndex >= 0)
		gvk.wristPanelRenderer[panelIndex]();
	gvk.wristPanelOffscreen = 0;
	flushStaticInstances();
	vkCmdEndRenderPass(gvk.frameCommands);
	return source;
}

static void
renderWristPanelTarget(int32 index, VkDescriptorSet scopeScene = VK_NULL_HANDLE,
                      const float32 *scopeProjection = nil, bool32 mirror = 0,
                      bool32 includePdaFirstPerson = 0)
{
	WristPanelTarget &panel = gWristPanels[index];
	if(!ensureWristPanelTarget(index))
		return;

	int32 width, height;
	panelDimensions(index, width, height);
	VkImage source = renderOffscreenPass(panel, width, height, index, scopeScene, scopeProjection, mirror, includePdaFirstPerson);
	copyWristPanelToRaster(panel, source, width, height);
}

void setPdaCameraWanted(bool32 wanted)
{
	gPdaCameraWanted = wanted;
	if(!wanted)
		gPdaCameraCullPoseValid = gPdaCameraCullProjValid = gPdaCameraCullProjDirty = 0;
}
bool32 isPdaCameraCaptureActive(void) { return gPdaCameraCapture; }

void setPdaCameraFrame(const float32 position[3], const float32 right[3],
    const float32 up[3], const float32 forward[3], float32 verticalFov, float32 aspect)
{
	if((!gPdaCameraWanted && !gPdaCameraCapture) || !position || !right || !up || !forward) return;
	memcpy(gPdaCameraPosition, position, sizeof(gPdaCameraPosition));
	memcpy(gPdaCameraRight, right, sizeof(gPdaCameraRight));
	memcpy(gPdaCameraUp, up, sizeof(gPdaCameraUp));
	memcpy(gPdaCameraForward, forward, sizeof(gPdaCameraForward));
	gPdaCameraFov = verticalFov;
	gPdaCameraAspect = aspect;
	gPdaCameraCullPoseValid = 1;
	gPdaCameraCullProjDirty = 1;
	if(!gPdaCameraCapture) return;
	float32 test[16];
	gPdaCameraFrameValid = PhysicalScopeMath::projection(test, gvk.worldToPlay,
		position, right, up, forward, verticalFov, aspect);
}

Raster *getPdaCameraRaster(void)
{
	if(!gPdaCameraCapture || !gPdaCameraFrameValid) return nil;
	return gWristPanels[PdaCameraTargetIndex].rasterFilled ?
		gWristPanels[PdaCameraTargetIndex].raster : nil;
}

void getSceneResolution(int32 *widthOut, int32 *heightOut)
{
	if(widthOut) *widthOut = (int32)gvk.sceneWidth;
	if(heightOut) *heightOut = (int32)gvk.sceneHeight;
}

bool32 requestPdaCameraCapture(int32 width, int32 height)
{
	if(!gvk.initialised || gPdaCapture.pending || gPdaCapture.inFlight) return 0;
	if(width < 64 || height < 64 || width > 4096 || height > 4096) return 0;
	gPdaCapture.reqWidth = width;
	gPdaCapture.reqHeight = height;
	gPdaCapture.pending = 1;
	return 1;
}

bool32 pollPdaCameraCapture(uint8 **rgbaOut, int32 *widthOut, int32 *heightOut)
{
	if(!rgbaOut || !widthOut || !heightOut) return 0;
	if(!gvk.initialised || !gPdaCapture.inFlight) return 0;
	if(gFrameSubmitSerial < gPdaCapture.submitSerial) return 0;
	const FrameContext &frame = gvk.frames[gPdaCapture.frameIndex];
	if(frame.submissionPending && vkGetFenceStatus(gvk.device, frame.fence) != VK_SUCCESS)
		return 0;
	if(!gPdaCapture.stagingMapped || gPdaCapture.width <= 0 || gPdaCapture.height <= 0){
		gPdaCapture.inFlight = 0;
		return 0;
	}
	const size_t pixelCount = (size_t)gPdaCapture.width * (size_t)gPdaCapture.height;
	uint8 *copy = new uint8[pixelCount * 4u];
	const uint8 *src = static_cast<const uint8 *>(gPdaCapture.stagingMapped);
	memcpy(copy, src, pixelCount * 4u);
	for(size_t i = 3; i < pixelCount * 4u; i += 4u)
		copy[i] = 255;
	*rgbaOut = copy;
	*widthOut = gPdaCapture.width;
	*heightOut = gPdaCapture.height;
	gPdaCapture.inFlight = 0;
	if(!gPdaCapture.pending)
		destroyPdaCaptureResources();
	return 1;
}

void releasePdaCameraCapture(uint8 *rgba)
{
	delete[] rgba;
}

static void
buildPdaCameraScene(SceneData &scene, float32 aspect, int32 width, int32 height)
{
	scene = *getSceneData();
	PhysicalScopeMath::projection(scene.viewProj[0], gvk.worldToPlay,
		gPdaCameraPosition, gPdaCameraRight, gPdaCameraUp, gPdaCameraForward,
		gPdaCameraFov, aspect);
	memcpy(scene.viewProj[1], scene.viewProj[0], sizeof(scene.viewProj[0]));
	memcpy(scene.previousViewProj, scene.viewProj, sizeof(scene.viewProj));
	scene.reflectionParams[0] = scene.reflectionParams[1] = 0.0f;
	scene.waterParams1[3] = 0.0f;
	scene.lightCount[2] = (float32)width;
	scene.lightCount[3] = (float32)height;
	for(int i = 0; i < 3; i++)
		scene.neoRimView[i] = gvk.worldToPlay[i]*gPdaCameraForward[0]+
			gvk.worldToPlay[4+i]*gPdaCameraForward[1]+gvk.worldToPlay[8+i]*gPdaCameraForward[2];
	for(int i = 0; i < 3; i++)
		scene.im2dParams[i+1] = gvk.worldToPlay[i]*gPdaCameraPosition[0]+
			gvk.worldToPlay[4+i]*gPdaCameraPosition[1]+
			gvk.worldToPlay[8+i]*gPdaCameraPosition[2]+gvk.worldToPlay[12+i];
}

static void
renderPdaCamera(void)
{
	if(!gPdaCameraCapture || !gPdaCameraFrameValid) return;

	// 1. Live viewfinder texture (640x480)
	{
		int32 vw = 0, vh = 0;
		panelDimensions(PdaCameraTargetIndex, vw, vh);
		SceneData scene;
		buildPdaCameraScene(scene, gPdaCameraAspect, vw, vh);
		renderWristPanelTarget(PdaCameraTargetIndex,
			uploadPhysicalScopeScene(scene, 1 + VEHICLE_MIRROR_COUNT),
			scene.viewProj[0], 0, 1);
	}

	// 2. Single-shot high-resolution capture to staging buffer
	if(gPdaCapture.pending && !gPdaCapture.inFlight){
		gPdaCapture.pending = 0;
		const int32 cw = gPdaCapture.reqWidth;
		const int32 ch = gPdaCapture.reqHeight;
		if(ensurePdaCaptureTarget(cw, ch)){
			SceneData capScene;
			buildPdaCameraScene(capScene, (float32)cw / (float32)ch, cw, ch);
			VkImage source = renderOffscreenPass(gPdaCapture.target, cw, ch, -1,
				uploadPhysicalScopeScene(capScene, 2 + VEHICLE_MIRROR_COUNT),
				capScene.viewProj[0], 0, 1);

			VkImageMemoryBarrier pre[2] = {};
			pre[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			pre[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			pre[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			pre[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			pre[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			pre[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			pre[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			pre[0].image = source;
			pre[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			pre[0].subresourceRange.levelCount = 1;
			pre[0].subresourceRange.layerCount =
				gvk.monoRenderPass != VK_NULL_HANDLE ? 1u : gvk.viewCount;

			pre[1] = pre[0];
			pre[1].srcAccessMask = 0;
			pre[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			pre[1].oldLayout = gPdaCapture.readbackLayoutValid ?
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
			pre[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			pre[1].image = gPdaCapture.readbackImage;
			pre[1].subresourceRange.layerCount = 1;
			vkCmdPipelineBarrier(gvk.frameCommands,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nil, 0, nil, 2, pre);

			VkImageBlit blit = {};
			blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			blit.srcSubresource.layerCount = 1;
			blit.srcOffsets[1].x = cw;
			blit.srcOffsets[1].y = ch;
			blit.srcOffsets[1].z = 1;
			blit.dstSubresource = blit.srcSubresource;
			blit.dstOffsets[1] = blit.srcOffsets[1];
			vkCmdBlitImage(gvk.frameCommands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				gPdaCapture.readbackImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				1, &blit, VK_FILTER_NEAREST);

			VkImageMemoryBarrier mid[2] = {};
			mid[0] = pre[0];
			mid[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			mid[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			mid[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			mid[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

			mid[1] = pre[1];
			mid[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			mid[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			mid[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			mid[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			vkCmdPipelineBarrier(gvk.frameCommands, VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nil, 0, nil, 2, mid);

			VkBufferImageCopy copy = {};
			copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			copy.imageSubresource.layerCount = 1;
			copy.imageExtent.width = (uint32)cw;
			copy.imageExtent.height = (uint32)ch;
			copy.imageExtent.depth = 1;
			vkCmdCopyImageToBuffer(gvk.frameCommands, gPdaCapture.readbackImage,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, gPdaCapture.stagingBuffer, 1, &copy);

			VkBufferMemoryBarrier hostBarrier = {};
			hostBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
			hostBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			hostBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			hostBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			hostBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			hostBarrier.buffer = gPdaCapture.stagingBuffer;
			hostBarrier.offset = 0;
			hostBarrier.size = gPdaCapture.stagingSize;
			vkCmdPipelineBarrier(gvk.frameCommands, VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nil, 1, &hostBarrier, 0, nil);

			gPdaCapture.readbackLayoutValid = 1;
			gPdaCapture.frameIndex = gvk.activeFrame;
			gPdaCapture.submitSerial = gFrameSubmitSerial + 1;
			gPdaCapture.inFlight = 1;
		}
	}
}

bool32 setVehicleMirrorFrame(int32 mirror, const float32 centre[3],
    const float32 right[3], const float32 up[3], const float32 normal[3],
    float32 halfWidth, float32 halfHeight, const float32 head[3],
    float32 drawDistance, int32 resolution, uint32 updateInterval)
{
	if(mirror < 0 || mirror >= VEHICLE_MIRROR_COUNT || !gvk.frameCommands ||
	   resolution < 0 || resolution >= VEHICLE_MIRROR_RESOLUTION_COUNT) return 0;
	auto &view = gMirrorViews[mirror];
	view.valid = VehicleMirrorProjection::build(view.projection, view.virtualEye,
		view.direction, gvk.worldToPlay, centre, right, up, normal, halfWidth, halfHeight, head, drawDistance);
	if(!view.valid) return 0;
	VehicleMirrorProjection::extractPlanes(view.projection, view.cullPlanes);
	view.target = MirrorTargetStart + resolution*VEHICLE_MIRROR_COUNT + mirror;
	auto &history = gMirrorHistory[mirror];
	const auto &panel = gWristPanels[view.target];
	const VkRenderPass auxPass =
		gvk.monoRenderPass != VK_NULL_HANDLE ? gvk.monoRenderPass : gvk.renderPass;
	history.ready = history.ready && history.target == view.target &&
		gMirrorFrame-history.seen <= 1 && panel.rasterFilled && panel.pass == auxPass;
	history.target = view.target;
	history.seen = gMirrorFrame;
	view.refresh = !history.ready || gMirrorFrame-history.updated >= updateInterval;
	gMirrorCollect |= view.refresh;
	gMirrorHands |= view.refresh;
	return 1;
}

Raster *
getVehicleMirrorRaster(int32 mirror)
{
	if(mirror < 0 || mirror >= VEHICLE_MIRROR_COUNT || !gMirrorViews[mirror].valid) return nil;
	return gMirrorHistory[mirror].ready ? gWristPanels[gMirrorViews[mirror].target].raster : nil;
}

static void
renderVehicleMirrors(void)
{
	for(int32 mirror = 0; mirror < VEHICLE_MIRROR_COUNT; mirror++){
		const auto &view = gMirrorViews[mirror];
		if(!view.valid || !view.refresh) continue;
		const int32 target = view.target;
		SceneData scene = *getSceneData();
		for(auto &eye : scene.viewProj) memcpy(eye, view.projection, sizeof(eye));
		memcpy(scene.previousViewProj, scene.viewProj, sizeof(scene.viewProj));
		scene.reflectionParams[0] = scene.reflectionParams[1] = 0.0f;
		scene.waterParams1[3] = 0.0f;
		int32 width, height;
		panelDimensions(target, width, height);
		scene.lightCount[2] = (float32)width;
		scene.lightCount[3] = (float32)height;
		for(int i = 0; i < 3; i++){
			scene.neoRimView[i] = view.direction[i];
			scene.im2dParams[i+1] = view.virtualEye[i];
		}
		renderWristPanelTarget(target, uploadPhysicalScopeScene(scene, 1+mirror), view.projection, 1);
		const VkRenderPass auxPass =
			gvk.monoRenderPass != VK_NULL_HANDLE ? gvk.monoRenderPass : gvk.renderPass;
		gMirrorHistory[mirror].ready = gWristPanels[target].rasterFilled && gWristPanels[target].pass == auxPass;
		gMirrorHistory[mirror].updated = gMirrorFrame;
	}
}

// The world has finished, but the final post pass has not run. Render the
// magnified scene, then load the original colour/depth to composite the lens
// at its real world position in both eyes. No previous-frame optic latency.
static void
renderPhysicalScope(void)
{
	if(!gScopeCapture || !gScopeFrameValid || gScopeLensDraws.empty()) return;
	SceneData scene = *getSceneData();
	if(!PhysicalScopeMath::projection(scene.viewProj[0], gvk.worldToPlay,
	       gScopePosition, gScopeRight, gScopeUp, gScopeForward,
	       gScopeFov, gScopeAspect)) return;
	memcpy(scene.viewProj[1], scene.viewProj[0], sizeof(scene.viewProj[0]));
	memcpy(scene.previousViewProj, scene.viewProj, sizeof(scene.viewProj));
	// Screen-space reflections belong to the eye cameras, not this optic.
	scene.reflectionParams[0] = scene.reflectionParams[1] = 0.0f;
	scene.waterParams1[3] = 0.0f;
	scene.lightCount[2] = scene.lightCount[3] = 512.0f;
	for(int i=0;i<3;i++) scene.neoRimView[i]=gvk.worldToPlay[i]*gScopeForward[0]+
		gvk.worldToPlay[4+i]*gScopeForward[1]+gvk.worldToPlay[8+i]*gScopeForward[2];
	for(int i = 0; i < 3; i++)
		scene.im2dParams[i+1] = gvk.worldToPlay[i]*gScopePosition[0]+
			gvk.worldToPlay[4+i]*gScopePosition[1]+
			gvk.worldToPlay[8+i]*gScopePosition[2]+gvk.worldToPlay[12+i];
	renderWristPanelTarget(WRIST_PANEL_COUNT, uploadPhysicalScopeScene(scene), scene.viewProj[0]);

	// Order the original scene's stored colour/depth/motion writes before
	// attachment loads. The lens texture has its own transfer->sample barrier.
	VkMemoryBarrier memory = {};
	memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	memory.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	memory.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
		VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	vkCmdPipelineBarrier(gvk.frameCommands, stages, stages, 0, 1, &memory,
		0, nil, 0, nil);
	VkRenderPassBeginInfo pass = {};
	pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	pass.renderPass = gScopeLoadPass;
	pass.framebuffer = gvk.frames[gvk.activeFrame].sceneFramebuffer;
	pass.renderArea.extent = { gvk.sceneWidth, gvk.sceneHeight };
	vkCmdBeginRenderPass(gvk.frameCommands, &pass, VK_SUBPASS_CONTENTS_INLINE);
	invalidateCommandBindCache();
	VkViewport viewport = {};
	viewport.width = (float32)gvk.sceneWidth;
	viewport.height = (float32)gvk.sceneHeight;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent = pass.renderArea.extent;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);
	VkDescriptorSet mainScene = getSceneDescriptor();
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
		getPipelineLayout(), 0, 1, &mainScene, 0, nil);
	rebindEnvironmentDescriptor(gvk.frameCommands);
	replayScopeDraws(gScopeLensDraws);
	flushStaticInstances();
	vkCmdEndRenderPass(gvk.frameCommands);
}

// Called from beginFrame with the command buffer recording and no render pass
// open yet. Everything the callbacks draw lands in their own texture.
static void
renderWristPanels(void)
{
	bool32 any = 0;
	for(int32 index = 0; index < WRIST_PANEL_COUNT; index++)
		if(gvk.wristPanelWanted[index] && gvk.wristPanelRenderer[index])
			any = 1;
	if(!any){
		for(int32 index = 0; index < WRIST_PANEL_COUNT; index++)
			gvk.wristPanelWanted[index] = 0;
		return;
	}

	// The draw paths refuse to record outside a frame, and a pipeline miss has
	// to defer rather than compile -- this driver does not return from a
	// compile while a pass is open. Both are keyed off inFrame, and from here
	// on both are true.
	gvk.inFrame = 1;
	gFxaaIntegerStencilActive=0;
	for(int32 index = 0; index < WRIST_PANEL_COUNT; index++){
		const bool32 wanted = gvk.wristPanelWanted[index];
		// One-shot: the game arms this every frame the panel is on screen, so
		// a menu or loading frame stops feeding it without extra bookkeeping.
		gvk.wristPanelWanted[index] = 0;
		if(wanted && gvk.wristPanelRenderer[index])
			renderWristPanelTarget(index);
	}
}

void
setWristPanelRenderer(int32 panel, void (*renderer)(void))
{
	if(panel >= 0 && panel < WRIST_PANEL_COUNT)
		gvk.wristPanelRenderer[panel] = renderer;
}

void
setWristPanelWanted(int32 panel, bool32 wanted)
{
	if(panel >= 0 && panel < WRIST_PANEL_COUNT)
		gvk.wristPanelWanted[panel] = wanted;
}

Raster*
getWristPanelRaster(int32 panel)
{
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return nil;
	return gWristPanels[panel].rasterFilled ? gWristPanels[panel].raster : nil;
}

bool32
isScopeCaptureActive(void)
{
	return gScopeCapture;
}

void
beginAuxiliaryFrame(void)
{
	++gMirrorFrame;
	beginVehicleMirrors();
	gMirrorHandDraws.clear();
	gPdaWeaponDraws.clear();
	gScopeCapture = gScopeWanted && ensureWristPanelTarget(WRIST_PANEL_COUNT);
	gScopeFrameValid = 0;
	gPdaCameraCapture = gPdaCameraWanted && ensureWristPanelTarget(PdaCameraTargetIndex);
	gPdaCameraFrameValid = 0;
	if(!gPdaCameraCapture)
		gPdaCameraCullPoseValid = gPdaCameraCullProjValid = gPdaCameraCullProjDirty = 0;
	else
		gPdaCameraCullProjDirty = 1;
	gScopeDrawRole = 0;
	gScopeWorldDraws.clear();
	gScopeLensDraws.clear();
	beginGpuProfilePass(GpuPassProfile::Wrist);
	renderWristPanels();
	endGpuProfilePass(GpuPassProfile::Wrist);
}

void
renderAuxiliaryPasses(void)
{
	renderPhysicalScope();
	renderVehicleMirrors();
	renderPdaCamera();
}

void
markPdaCameraCullProjDirty(void)
{
	gPdaCameraCullProjDirty = 1;
}

void
cancelPdaCameraCaptureInFlight(void)
{
	gPdaCapture.inFlight = 0;
}

void
destroyAuxiliaryResources(void)
{
	for(int32 panel = 0; panel < PanelTargetCount; panel++){
		destroyWristPanelTarget(gWristPanels[panel]);
		if(gWristPanels[panel].raster){
			gWristPanels[panel].raster->destroy();
			gWristPanels[panel].raster = nil;
		}
	}
	destroyPdaCaptureResources();
	gPdaCameraCapture = gPdaCameraWanted = gPdaCameraFrameValid = 0;
	gPdaCameraCullPoseValid = gPdaCameraCullProjValid = gPdaCameraCullProjDirty = 0;
	gScopeCapture = gScopeWanted = gScopeFrameValid = 0;
	gScopeWorldDraws.clear();
	gScopeLensDraws.clear();
	gMirrorHandDraws.clear();
	gPdaWeaponDraws.clear();
	beginVehicleMirrors(1);
}

} // namespace vulkan
} // namespace rw

#endif // RW_VULKAN
