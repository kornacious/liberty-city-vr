#include <stdio.h>
#include <string.h>
#include <assert.h>

#include "../rwbase.h"
#include "../rwerror.h"
#include "../rwplg.h"
#include "../rwrender.h"
#include "../rwpipeline.h"
#include "../rwobjects.h"
#include "../rwengine.h"
#include "rwvk.h"
#include "PipelineCacheIO.h"
#include "rwvkimpl.h"
#include "vkbindless_slots.h"
#include "vkshadow.h"
#include "vkpostfx_tier.h"
#include "DebugVisualization.h"

#define PLUGIN_ID ID_DRIVER

#ifdef RW_VULKAN

#include "VulkanPlatform.h"

#include <vector>
#include <algorithm>
#include <unordered_map>

static const uint32_t kWorldInstancedVertSpv[] =
#include "rw_world_instanced_vert.h"
;
static const uint32_t kWorldArrayVertSpv[] =
#include "rw_world_array_vert.h"
;
static const uint32_t kWorldArrayCrossVertSpv[] =
#include "rw_world_array_cross_vert.h"
;
static const uint32_t kWorldArrayCrossFragSpv[] =
#include "rw_world_array_cross_frag.h"
;
static const uint32_t kWorldArrayDualVertSpv[] =
#include "rw_world_array_dual_vert.h"
;
static const uint32_t kWorldArrayDualFragSpv[] =
#include "rw_world_array_dual_frag.h"
;
static const uint32_t kWorldArrayFragSpv[] =
#include "rw_world_array_frag.h"
;
static const uint32_t kWorldVertSpv[] =
#include "rw_world_vert.h"
;
static const uint32_t kNeo0Spv[] =
#include "rw_world_neo0_frag.h"
;
static const uint32_t kNeo1Spv[] =
#include "rw_world_neo1_frag.h"
;
static const uint32_t kNeo0EarlyDepthSpv[] =
#include "rw_world_neo0_early_depth_frag.h"
;
static const uint32_t kNeo1EarlyDepthSpv[] =
#include "rw_world_neo1_early_depth_frag.h"
;
static const uint32_t kWorldFragSpv[] =
#include "rw_world_frag.h"
;
static const uint32_t kWorldNoEffectsFragSpv[] =
#include "rw_world_noeffects_frag.h"
;
static const uint32_t kWorldEarlyDepthFragSpv[] =
#include "rw_world_early_depth_frag.h"
;
static const uint32_t kWorldEffectsEarlyDepthFragSpv[] =
#include "rw_world_effects_early_depth_frag.h"
;
static const uint32_t kWorldBindlessVertSpv[] =
#include "rw_world_bindless_vert.h"
;
static const uint32_t kWorldBindlessFragSpv[] =
#include "rw_world_bindless_frag.h"
;
static const uint32_t kIm2DVertSpv[] =
#include "rw_im2d_vert.h"
;
static const uint32_t kIm2DFragSpv[] =
#include "rw_im2d_frag.h"
;
static const uint32_t kIm2DNoCoverageFragSpv[] =
#include "rw_im2d_nocoverage_frag.h"
;
static const uint32_t kIm3DVertSpv[] =
#include "rw_im3d_vert.h"
;
static const uint32_t kSkinVertSpv[] =
#include "rw_skin_vert.h"
;

namespace rw {
namespace vulkan {

// A descriptor can be shared across frame slots only while it is immutable.
// A raster may use several samplers in one recording (world, masks and HUD).
// Rewriting one per-frame set would invalidate the draws already binding it.
struct TextureDescriptorEntry
{
	VkImageView view;
	uint32 samplerKey;
	VkDescriptorSet set;
};
static std::unordered_map<VulkanRaster*, std::vector<TextureDescriptorEntry>>
	textureDescriptors;
static std::unordered_map<uint64, VkPipeline> pipelineMap;
struct StereoPipelineDesc {
	uint64 key;
	uint32 shader;
	VkPrimitiveTopology topology;
	RenderState state;
};
static std::unordered_map<VkPipeline, StereoPipelineDesc> pipelineDescMap;
static BindlessSlotAllocator gBindlessSlots(BindlessSlotAllocator::kDefaultCapacity);

static void
clearTextureDescriptorCache(void)
{
	// DEVICECLOSE waits for the GPU before stateShutdown. The descriptor pool
	// owns the Vulkan sets and releases them together during that shutdown.
	for(auto &kv : textureDescriptors){
		if(kv.first){
			kv.first->cachedDescriptorView = VK_NULL_HANDLE;
			kv.first->cachedDescriptorSet = VK_NULL_HANDLE;
			kv.first->cachedDescriptorKey = 0;
		}
	}
	textureDescriptors.clear();
}

namespace {

struct PipelineEntry
{
	uint64 key;
	VkPipeline pipeline;
};

// A pipeline asked for during a frame, to be built before the next render pass
// opens. The render state is captured because it is what the build reads.
struct PendingPipeline
{
	uint64 key;
	uint32 shader;
	VkPrimitiveTopology topology;
	RenderState state;
};

struct StateFrame
{
	VkDescriptorSet sceneDescriptor;
	VkBuffer sceneBuffer;
	VkDeviceMemory sceneMemory;
	void *sceneMapped;
	struct AuxiliaryScene {
		VkDescriptorSet descriptor;
		VkBuffer buffer;
		VkDeviceMemory memory;
		void *mapped;
	} auxiliaryScenes[1 + VEHICLE_MIRROR_COUNT + 2];
	// Interface coverage: the Im2D fragment shader marks the coarse screen
	// cells it touched with atomics, and two frames later -- when this slot's
	// fence has been waited and its image is the one the reflections sample
	// -- the CPU reads the mask back and hands it to the world shader, so a
	// help box never ends up mirrored in a car door.
	VkBuffer coverageBuffer;
	VkDeviceMemory coverageMemory;
	uint32 *coverageMapped;

	VkDescriptorSet boneDescriptor;
	VkBuffer dynamicBuffer;
	VkDeviceMemory dynamicMemory;
	uint8 *dynamicMapped;
	VkDeviceSize dynamicCapacity;
	VkDeviceSize dynamicOffset;
	bool32 dynamicOverflowReported;
	VkBuffer instanceBuffer;
	VkDeviceMemory instanceMemory;
	uint8 *instanceMapped;
	VkDeviceSize instanceOffset;
	VkBuffer crossArrayBuffer;
	VkDeviceMemory crossArrayMemory;
	uint8 *crossArrayMapped;
	VkDescriptorSet crossArrayDescriptor;
	StaticArrayBatch::CrossObjectCursor crossArrayCursor;
	VkBuffer bindlessDrawBuffer;
	VkDeviceMemory bindlessDrawMemory;
	BindlessDrawData *bindlessDrawMapped;
	VkDescriptorSet bindlessDrawDescriptor;
	VkBuffer bindlessIndirectBuffer;
	VkDeviceMemory bindlessIndirectMemory;
	VkDrawIndexedIndirectCommand *bindlessIndirectMapped;
	uint32 bindlessDrawCursor;
};
constexpr uint32 CrossArrayCapacity=144*1024;
constexpr uint32 CrossArrayUniformBytes=StaticArrayBatch::CrossObjectPageSize*sizeof(CrossArrayObject);
static_assert(CrossArrayUniformBytes<=16384 && sizeof(CrossArrayObject)==96,"Cross-array std140 layout");

struct State
{
	VkDescriptorSetLayout sceneLayout;
	VkDescriptorSetLayout textureLayout;
	VkDescriptorSetLayout boneLayout;
	VkDescriptorSetLayout bindlessLayout;
	VkDescriptorSetLayout bindlessDrawLayout;
	VkPipelineLayout pipelineLayout;
	VkPipelineLayout bindlessPipelineLayout;
	VkPipelineCache pipelineCache;
	VkDescriptorPool descriptorPool;
	VkDescriptorPool bindlessPool;
	VkDescriptorSet bindlessSet;
	VkShaderModule bindlessVertModule;
	VkShaderModule bindlessFragModule;
	VkPipeline bindlessWorldPipelines[2]; // [0]=CULLNONE, [1]=CULLBACK
	bool32 bindlessReady;
	bool32 bindlessWorldReady;

	VkDeviceSize boneAlignment;

	SceneData scene;
	StateFrame frames[NUM_FRAME_CONTEXTS];
	uint32 activeFrame;

	VkShaderModule modules[SHADER_COUNT][2];	// [variant][0=vert,1=frag]
	VkShaderModule im2dCoverageModule;
	VkShaderModule worldNoEffectsModule;
	VkShaderModule worldEarlyDepthModule;
	VkShaderModule worldEffectsEarlyDepthModule;
	VkShaderModule neoModules[2];
	VkShaderModule neoEarlyDepthModules[2];

	std::vector<PipelineEntry> pipelines;
	std::vector<PendingPipeline> pending;
	struct PipelineL1Slot {
		uint64 key;
		VkPipeline pipeline;
	};
	PipelineL1Slot pipelineL1[64];
	uint64 lastPipelineKey;
	VkPipeline lastPipeline;
	bool32 lastPipelineValid;

	// Sampler cache, indexed by the packed sampler key. Sized for the
	// whole key: at 64 the two trilinear modes ran past the end and were
	// folded back onto slot zero, so every world texture shared whichever
	// sampler happened to be built first.
	VkSampler samplers[512];

	// 1x1 white texture bound for untextured materials, so no shader variant
	// or descriptor gymnastics are needed for the untextured case.
	VkImage whiteImage;
	VkDeviceMemory whiteMemory;
	VkImageView whiteView;
	VkDescriptorSet whiteDescriptor;
	// The same white pixel as a one-layer array view: the reflection block's
	// previous-frame binding is a sampler2DArray and a plain 2D view cannot
	// legally stand in for it.
	VkImageView whiteViewArray;

	// The water normal map, generated at startup: a tileable Gaussian wave
	// field, not a handful of sines. Authored-normal-map water is the whole
	// visual difference between procedural banding and the HL2-class look,
	// and generating it here keeps the repository free of binary assets.
	VkImage waterImage;
	VkDeviceMemory waterMemory;
	VkImageView waterView;

	// Set 3: the vehicle env streak texture plus the previous frame's scene
	// colour, rewritten and bound once per frame in beginFrame.
	VkDescriptorSetLayout envLayout;
	VkDescriptorSet envDescriptors[NUM_FRAME_CONTEXTS];

	bool32 initialised;
};

State gs;

const VkDeviceSize DYNAMIC_CAPACITY = 8 * 1024 * 1024;
const VkDeviceSize INSTANCE_CAPACITY = 256 * 1024;
// Sized for full-map residency: both islands' texture dictionaries stay
// loaded at once on the headset build.
const uint32 MAX_TEXTURE_DESCRIPTORS = 8192;

VkBlendFactor
blendFactor(uint32 rwBlend)
{
	switch(rwBlend){
	case BLENDZERO:          return VK_BLEND_FACTOR_ZERO;
	case BLENDONE:           return VK_BLEND_FACTOR_ONE;
	case BLENDSRCCOLOR:      return VK_BLEND_FACTOR_SRC_COLOR;
	case BLENDINVSRCCOLOR:   return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
	case BLENDSRCALPHA:      return VK_BLEND_FACTOR_SRC_ALPHA;
	case BLENDINVSRCALPHA:   return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	case BLENDDESTALPHA:     return VK_BLEND_FACTOR_DST_ALPHA;
	case BLENDINVDESTALPHA:  return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
	case BLENDDESTCOLOR:     return VK_BLEND_FACTOR_DST_COLOR;
	case BLENDINVDESTCOLOR:  return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
	case BLENDSRCALPHASAT:   return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
	default:                 return VK_BLEND_FACTOR_ONE;
	}
}

// The same factor for the alpha channel. A colour-derived factor has an alpha
// counterpart -- SRC_COLOR becomes SRC_ALPHA -- and using the colour form on
// the alpha channel produces a different result. Mirrors the pairs the D3D12
// backend sets in getPipelineBlend.
VkBlendFactor
alphaBlendFactor(uint32 rwBlend)
{
	switch(rwBlend){
	case BLENDSRCCOLOR:      return VK_BLEND_FACTOR_SRC_ALPHA;
	case BLENDINVSRCCOLOR:   return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	case BLENDDESTCOLOR:     return VK_BLEND_FACTOR_DST_ALPHA;
	case BLENDINVDESTCOLOR:  return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
	default:                 return blendFactor(rwBlend);
	}
}

VkCullModeFlags
cullMode(uint32 rwCull)
{
	switch(rwCull){
	case CULLNONE:  return VK_CULL_MODE_NONE;
	case CULLBACK:  return VK_CULL_MODE_BACK_BIT;
	case CULLFRONT: return VK_CULL_MODE_FRONT_BIT;
	default:        return VK_CULL_MODE_NONE;
	}
}

VkFilter
minMagFilter(uint32 rwFilter)
{
	switch(rwFilter){
	case Texture::NEAREST:
	case Texture::MIPNEAREST:
		return VK_FILTER_NEAREST;
	default:
		return VK_FILTER_LINEAR;
	}
}

VkSamplerMipmapMode
mipmapMode(uint32 rwFilter)
{
	switch(rwFilter){
	case Texture::MIPNEAREST:
	case Texture::LINEARMIPNEAREST:
		return VK_SAMPLER_MIPMAP_MODE_NEAREST;
	default:
		return VK_SAMPLER_MIPMAP_MODE_LINEAR;
	}
}

VkSamplerAddressMode
addressMode(uint32 rwAddress)
{
	switch(rwAddress){
	case Texture::MIRROR: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
	case Texture::CLAMP:  return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	case Texture::BORDER: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	default:              return VK_SAMPLER_ADDRESS_MODE_REPEAT;
	}
}

// bias (2 bits) | filter (3) | addressU (2) | addressV (2)
uint32
makeSamplerKey(uint32 filter, uint32 addressU, uint32 addressV,
               uint32 bias)
{
	const uint32 f = (filter - 1) & 0x7;
	const uint32 u = (addressU - 1) & 0x3;
	const uint32 v = (addressV - 1) & 0x3;
	return ((bias & 0x3) << 7) | (f << 4) | (u << 2) | v;
}

VkSampler
getSampler(uint32 key, uint32 filter, uint32 addressU, uint32 addressV)
{
	if(key >= 512)
		key = 0;
	if(gs.samplers[key] != VK_NULL_HANDLE)
		return gs.samplers[key];

	VkSamplerCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	info.magFilter = minMagFilter(filter);
	info.minFilter = minMagFilter(filter);
	info.mipmapMode = mipmapMode(filter);
	info.addressModeU = addressMode(addressU);
	info.addressModeV = addressMode(addressV);
	info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	// Half a level per step, taken from the key rather than the state so
	// a cached sampler always matches the bias it was built for.
	info.mipLodBias = (float32)((key >> 7) & 0x3)*0.5f;
	// Every texture now carries a chain whether its TXD shipped one or
	// not, so a material that asked for plain NEAREST or LINEAR has to be
	// held at the base level. Without this the interface sheets, the fonts
	// and the radar would start minifying along with the world.
	info.maxLod = filter == Texture::NEAREST || filter == Texture::LINEAR ?
		0.0f : VK_LOD_CLAMP_NONE;
	// Only enable anisotropic filtering on mipmapped samplers. 2D HUD, fonts,
	// radar and single-level textures clamp maxLod to 0 and get no benefit
	// from anisotropy while paying extra sampler-unit cycles on mobile GPUs.
	if(gvk.deviceFeatures.samplerAnisotropy && info.maxLod != 0.0f){
		info.anisotropyEnable = VK_TRUE;
		float32 desired = gvk.maxAnisotropy > 0.0f ? gvk.maxAnisotropy :
#if defined(__ANDROID__)
			4.0f;
#else
			16.0f;
#endif
		if(desired < 1.0f) desired = 1.0f;
		if(desired > gvk.deviceProperties.limits.maxSamplerAnisotropy)
			desired = gvk.deviceProperties.limits.maxSamplerAnisotropy;
		info.maxAnisotropy = desired;
	}
	if(vkCreateSampler(gvk.device, &info, nil, &gs.samplers[key]) != VK_SUCCESS){
		VKERR("vkCreateSampler failed for key %u", key);
		return VK_NULL_HANDLE;
	}
	return gs.samplers[key];
}

uint64
makePipelineKey(uint32 shader, VkPrimitiveTopology topology)
{
	const bool32 blend = gstate.vertexAlphaEnabled;
	const bool32 alphaTest = gstate.alphaTestFunction != ALPHAALWAYS;
	const bool32 strictIm2D =
		shader == SHADER_IM2D && getImmediate2DStrictDepth();
	uint64 key = 0;
	key |= (uint64)(shader & 0x7);
	key |= (uint64)(topology & 0xF) << 3;
	key |= (uint64)(blend ? 1 : 0) << 7;
	// Blend factors have no effect when blending is disabled. Do not compile
	// duplicate opaque pipelines for factors left over by shadows/coronas.
	key |= (uint64)((blend ? gstate.srcBlend : BLENDSRCALPHA) & 0xF) << 8;
	key |= (uint64)((blend ? gstate.dstBlend : BLENDINVSRCALPHA) & 0xF) << 12;
	key |= (uint64)(gstate.zTestEnabled ? 1 : 0) << 16;
	key |= (uint64)(gstate.zWriteEnabled ? 1 : 0) << 17;
	key |= (uint64)(gstate.cullMode & 0x3) << 18;
	key |= (uint64)(alphaTest ? 1 : 0) << 20;
	key |= (uint64)(strictIm2D ? 1 : 0) << 21;
	key |= (uint64)(shader != SHADER_IM2D && worldEffectsActive() ? 1 : 0) << 22;
	key |= (uint64)(shader == SHADER_IM2D && reflectionCoverageActive() ? 1 : 0) << 23;
	key |= uint64(gvk.neoEnabled && (shader==SHADER_WORLD || shader==SHADER_SKIN || shader==SHADER_WORLD_INSTANCED))<<24;
    const bool meshShader=shader==SHADER_WORLD || shader==SHADER_SKIN || shader==SHADER_WORLD_INSTANCED;
    key |= uint64(DebugVisualization::IsOverdraw() && meshShader)<<25;
    key |= uint64(DebugVisualization::MeshDebug() && meshShader)<<26;
    key |= uint64(DebugVisualization::Get().shading==DebugVisualization::DepthOverdraw && meshShader)<<27;
    key |= uint64(DebugVisualization::IsHiddenWire() && meshShader && topology!=VK_PRIMITIVE_TOPOLOGY_LINE_LIST)<<28;
    key |= uint64(gvk.wristPanelOffscreen != 0 && gvk.monoRenderPass != VK_NULL_HANDLE) << 29;
	return key;
}

VkShaderModule
createModule(const uint32_t *code, size_t byteSize)
{
	VkShaderModuleCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	info.codeSize = byteSize;
	info.pCode = code;
	VkShaderModule module = VK_NULL_HANDLE;
	if(vkCreateShaderModule(gvk.device, &info, nil, &module) != VK_SUCCESS)
		VKERR("vkCreateShaderModule failed");
	return module;
}

// The water normal map: a 256x256 tileable Gaussian wave field with a mip
// chain, built once at startup. Integer wavenumbers keep the tile seamless,
// and the falling spectrum across fifty-odd components is what reads as
// chop where a handful of sines reads as interference bands. Generated here
// so the repository ships no binary asset and the player pushes nothing.
static std::string gPipelineCachePath;

bool32
createWaterNormalTexture(void)
{
	enum { SIZE = 256, MIPS = 6, WAVES = 52 };
	std::vector<float32> height(SIZE*SIZE, 0.0f);
	std::vector<uint8> pixels((SIZE*SIZE*4*4)/3 + 256, 0);

	// Fixed seed: the texture is part of the look, not a dice roll.
	uint32 seed = 0x57A7E12Bu;
	struct Wave { float32 kx, ky, amp, phase; };
	Wave waves[WAVES];
	for(int i = 0; i < WAVES; i++){
		int kx = 0, ky = 0;
		while(kx == 0 && ky == 0){
			seed = seed*1664525u + 1013904223u;
			kx = (int)(seed >> 28) - 8;
			seed = seed*1664525u + 1013904223u;
			ky = (int)(seed >> 28) - 8;
		}
		waves[i].kx = (float32)kx;
		waves[i].ky = (float32)ky;
		const float32 k2 = (float32)(kx*kx + ky*ky);
		seed = seed*1664525u + 1013904223u;
		const float32 jitter =
			(float32)(seed >> 8)/(float32)0x00FFFFFF;
		waves[i].amp = (0.6f + 0.4f*jitter)/(1.0f + k2*0.6f);
		seed = seed*1664525u + 1013904223u;
		waves[i].phase =
			(float32)(seed >> 8)/(float32)0x00FFFFFF*6.2831853f;
	}
	const float32 cycle = 6.2831853f/(float32)SIZE;
	float32 minH = 1e9f, maxH = -1e9f;
	for(int y = 0; y < SIZE; y++)
		for(int x = 0; x < SIZE; x++){
			float32 h = 0.0f;
			for(int i = 0; i < WAVES; i++)
				h += waves[i].amp*
					cosf((waves[i].kx*(float32)x +
					      waves[i].ky*(float32)y)*cycle +
					     waves[i].phase);
			height[y*SIZE + x] = h;
			if(h < minH) minH = h;
			if(h > maxH) maxH = h;
		}
	const float32 invHeightRange = (maxH - minH) > 1e-5f ? 1.0f/(maxH - minH) : 1.0f;

	// Base level from wrapped central differences, then a box filter down
	// the chain so distant water settles instead of sparkling. Store the
	// normalized seamless wave height in alpha for organic wet-road puddles.
	uint32 levelOffsets[MIPS];
	uint32 offset = 0;
	const float32 slopeScale = 2.4f;
	levelOffsets[0] = 0;
	for(int y = 0; y < SIZE; y++)
		for(int x = 0; x < SIZE; x++){
			const float32 hx = height[y*SIZE + ((x+1)&(SIZE-1))] -
				height[y*SIZE + ((x-1)&(SIZE-1))];
			const float32 hy =
				height[((y+1)&(SIZE-1))*SIZE + x] -
				height[((y-1)&(SIZE-1))*SIZE + x];
			float32 nx = -hx*slopeScale, ny = -hy*slopeScale, nz = 1.0f;
			const float32 inverseLength =
				1.0f/sqrtf(nx*nx + ny*ny + nz*nz);
			const float32 normH = (height[y*SIZE + x] - minH)*invHeightRange;
			uint8 *p = &pixels[(y*SIZE + x)*4];
			p[0] = (uint8)((nx*inverseLength*0.5f + 0.5f)*255.0f);
			p[1] = (uint8)((ny*inverseLength*0.5f + 0.5f)*255.0f);
			p[2] = (uint8)((nz*inverseLength*0.5f + 0.5f)*255.0f);
			p[3] = (uint8)(normH < 0.0f ? 0.0f : (normH > 1.0f ? 255.0f : normH*255.0f));
		}
	offset = SIZE*SIZE*4;
	for(int level = 1; level < MIPS; level++){
		const int parent = SIZE >> (level-1);
		const int size = SIZE >> level;
		const uint8 *src = &pixels[levelOffsets[level-1]];
		levelOffsets[level] = offset;
		uint8 *dst = &pixels[offset];
		for(int y = 0; y < size; y++)
			for(int x = 0; x < size; x++){
				float32 nx = 0.0f, ny = 0.0f, nz = 0.0f, alphaSum = 0.0f;
				for(int sy = 0; sy < 2; sy++)
					for(int sx = 0; sx < 2; sx++){
						const uint8 *s = &src[((y*2+sy)*parent +
						                       x*2+sx)*4];
						nx += (float32)s[0]/127.5f - 1.0f;
						ny += (float32)s[1]/127.5f - 1.0f;
						nz += (float32)s[2]/127.5f - 1.0f;
						alphaSum += (float32)s[3];
					}
				const float32 inverseLength =
					1.0f/sqrtf(nx*nx + ny*ny + nz*nz);
				uint8 *p = &dst[(y*size + x)*4];
				p[0] = (uint8)((nx*inverseLength*0.5f + 0.5f)*255.0f);
				p[1] = (uint8)((ny*inverseLength*0.5f + 0.5f)*255.0f);
				p[2] = (uint8)((nz*inverseLength*0.5f + 0.5f)*255.0f);
				p[3] = (uint8)(alphaSum * 0.25f + 0.5f);
			}
		offset += size*size*4;
	}

	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
	imageInfo.extent.width = SIZE;
	imageInfo.extent.height = SIZE;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = MIPS;
	imageInfo.arrayLayers = 1;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
		VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil,
	                 &gs.waterImage) != VK_SUCCESS)
		return 0;
	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, gs.waterImage, &requirements);
	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &gs.waterMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gs.waterImage,
	                     gs.waterMemory, 0) != VK_SUCCESS)
		return 0;

	VkBuffer staging = VK_NULL_HANDLE;
	VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
	if(!createBuffer(offset, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
	                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &staging, &stagingMemory))
		return 0;
	void *mapped = nil;
	vkMapMemory(gvk.device, stagingMemory, 0, offset, 0, &mapped);
	memcpy(mapped, pixels.data(), offset);
	vkUnmapMemory(gvk.device, stagingMemory);

	VkCommandBuffer commandBuffer = beginOneShot();
	transitionImageLayout(commandBuffer, gs.waterImage,
	                      VK_IMAGE_ASPECT_COLOR_BIT, MIPS,
	                      VK_IMAGE_LAYOUT_UNDEFINED,
	                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
	VkBufferImageCopy regions[MIPS] = {};
	for(int level = 0; level < MIPS; level++){
		regions[level].bufferOffset = levelOffsets[level];
		regions[level].imageSubresource.aspectMask =
			VK_IMAGE_ASPECT_COLOR_BIT;
		regions[level].imageSubresource.mipLevel = level;
		regions[level].imageSubresource.layerCount = 1;
		regions[level].imageExtent.width = SIZE >> level;
		regions[level].imageExtent.height = SIZE >> level;
		regions[level].imageExtent.depth = 1;
	}
	vkCmdCopyBufferToImage(commandBuffer, staging, gs.waterImage,
	                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	                       MIPS, regions);
	transitionImageLayout(commandBuffer, gs.waterImage,
	                      VK_IMAGE_ASPECT_COLOR_BIT, MIPS,
	                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	endOneShot(commandBuffer);
	vkDestroyBuffer(gvk.device, staging, nil);
	vkFreeMemory(gvk.device, stagingMemory, nil);

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = gs.waterImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = MIPS;
	viewInfo.subresourceRange.layerCount = 1;
	return vkCreateImageView(gvk.device, &viewInfo, nil,
	                         &gs.waterView) == VK_SUCCESS;
}

bool32
createWhiteTexture(void)
{
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
	imageInfo.extent.width = 1;
	imageInfo.extent.height = 1;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 1;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &gs.whiteImage) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, gs.whiteImage, &requirements);
	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gs.whiteMemory) != VK_SUCCESS)
		return 0;
	vkBindImageMemory(gvk.device, gs.whiteImage, gs.whiteMemory, 0);

	VkBuffer staging = VK_NULL_HANDLE;
	VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
	if(!createBuffer(4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
	                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &staging, &stagingMemory))
		return 0;
	void *mapped = nil;
	vkMapMemory(gvk.device, stagingMemory, 0, 4, 0, &mapped);
	const uint8 white[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
	memcpy(mapped, white, 4);
	vkUnmapMemory(gvk.device, stagingMemory);

	VkCommandBuffer commandBuffer = beginOneShot();
	transitionImageLayout(commandBuffer, gs.whiteImage, VK_IMAGE_ASPECT_COLOR_BIT, 1,
	                      VK_IMAGE_LAYOUT_UNDEFINED,
	                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
	VkBufferImageCopy region = {};
	region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	region.imageSubresource.layerCount = 1;
	region.imageExtent.width = 1;
	region.imageExtent.height = 1;
	region.imageExtent.depth = 1;
	vkCmdCopyBufferToImage(commandBuffer, staging, gs.whiteImage,
	                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
	transitionImageLayout(commandBuffer, gs.whiteImage, VK_IMAGE_ASPECT_COLOR_BIT, 1,
	                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	endOneShot(commandBuffer);

	vkDestroyBuffer(gvk.device, staging, nil);
	vkFreeMemory(gvk.device, stagingMemory, nil);

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = gs.whiteImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = 1;
	if(vkCreateImageView(gvk.device, &viewInfo, nil, &gs.whiteView) != VK_SUCCESS)
		return 0;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	if(vkCreateImageView(gvk.device, &viewInfo, nil,
	                     &gs.whiteViewArray) != VK_SUCCESS)
		return 0;

	VkDescriptorSetAllocateInfo setInfo = {};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	setInfo.descriptorPool = gs.descriptorPool;
	setInfo.descriptorSetCount = 1;
	setInfo.pSetLayouts = &gs.textureLayout;
	if(vkAllocateDescriptorSets(gvk.device, &setInfo, &gs.whiteDescriptor) != VK_SUCCESS)
		return 0;

	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		setInfo.pSetLayouts = &gs.envLayout;
		if(vkAllocateDescriptorSets(gvk.device, &setInfo,
		                            &gs.envDescriptors[i]) != VK_SUCCESS)
			return 0;
	}

	VkDescriptorImageInfo imageDescriptor = {};
	imageDescriptor.sampler = getSampler(makeSamplerKey(Texture::LINEAR,
	                                                    Texture::WRAP, Texture::WRAP, 0),
	                                     Texture::LINEAR, Texture::WRAP, Texture::WRAP);
	imageDescriptor.imageView = gs.whiteView;
	imageDescriptor.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

	VkWriteDescriptorSet write = {};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = gs.whiteDescriptor;
	write.dstBinding = 0;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	write.pImageInfo = &imageDescriptor;
	vkUpdateDescriptorSets(gvk.device, 1, &write, 0, nil);
	return 1;
}

} // namespace

// ---------------------------------------------------------------------------

static void
warmStandardPipelines(void)
{
	const RenderState saved = gstate;
	gstate.srcBlend = BLENDSRCALPHA;
	gstate.dstBlend = BLENDINVSRCALPHA;
	// Test and write are independent: fading/glass/particles commonly test
	// existing depth without writing it. The old paired loop missed them.
	for(int blend = 0; blend < 2; blend++)
	for(int depthTest = 0; depthTest < 2; depthTest++)
	for(int depthWrite = 0; depthWrite < 2; depthWrite++)
	for(int alphaTest = 0; alphaTest < 2; alphaTest++)
	for(int cull = 0; cull < 2; cull++){
		gstate.vertexAlphaEnabled = blend;
		gstate.zTestEnabled = depthTest;
		gstate.zWriteEnabled = depthWrite;
		gstate.cullMode = cull ? CULLBACK : CULLNONE;
		gstate.alphaTestFunction = alphaTest ? ALPHAGREATEREQUAL : ALPHAALWAYS;
		for(uint32 shader = 0; shader < SHADER_COUNT; shader++){
			if((shader==SHADER_WORLD_ARRAY || shader==SHADER_WORLD_ARRAY_CROSS ||
			    shader==SHADER_WORLD_ARRAY_DUAL) &&
			   (blend||!depthTest||!depthWrite||alphaTest)) continue;
			if(shader==SHADER_WORLD_INSTANCED &&
			   (!depthTest||!depthWrite||(!blend&&alphaTest)||(blend&&!alphaTest))) continue;
			getPipeline(shader, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
		}
	}
	// Also warm the core 1x mono auxiliary pipelines (wrist panels, mirrors, scope)
	// so offscreen targets render on frame 0 without mid-frame compilation drops.
	if(gvk.monoRenderPass != VK_NULL_HANDLE){
		const bool32 prevOffscreen = gvk.wristPanelOffscreen;
		gvk.wristPanelOffscreen = 1;
		for(int blend = 0; blend < 2; blend++)
		for(int alphaTest = 0; alphaTest < 2; alphaTest++){
			gstate.vertexAlphaEnabled = blend;
			gstate.zTestEnabled = blend ? 0 : 1;
			gstate.zWriteEnabled = blend ? 0 : 1;
			gstate.cullMode = CULLNONE;
			gstate.alphaTestFunction = alphaTest ? ALPHAGREATEREQUAL : ALPHAALWAYS;
			getPipeline(SHADER_IM2D, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
			getPipeline(SHADER_IM3D, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
			gstate.zTestEnabled = 1;
			gstate.zWriteEnabled = blend ? 0 : 1;
			gstate.cullMode = CULLBACK;
			getPipeline(SHADER_WORLD, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
			getPipeline(SHADER_SKIN, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
		}
		gvk.wristPanelOffscreen = prevOffscreen;
	}
	// Pre-warm sun shadow pipelines if sun shadows are enabled at startup so
	// the first outdoor frame does not hitch compiling shadow shader variants.
	prewarmSunShadowPipelines();
	gstate = saved;
}

bool32
stateInit(void)
{
	if(gs.initialised)
		return 1;
	// Preserve a pipeline cache lazily created before stateInit() (e.g., by
	// Hi-Z compute or PostFX pipeline creation) so it is reused and destroyed
	// once in stateShutdown().
	const VkPipelineCache existingPipelineCache = gs.pipelineCache;
	gs = State{};
	gs.pipelineCache = existingPipelineCache;

	VkDescriptorSetLayoutBinding sceneBindings[2] = {};
	sceneBindings[0].binding = 0;
	sceneBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	sceneBindings[0].descriptorCount = 1;
	sceneBindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	// The interface coverage mask the Im2D fragment shader writes with
	// atomics; only rw_im2d.frag declares it.
	sceneBindings[1].binding = 1;
	sceneBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	sceneBindings[1].descriptorCount = 1;
	sceneBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	VkDescriptorSetLayoutCreateInfo sceneLayoutInfo = {};
	sceneLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	sceneLayoutInfo.bindingCount = 2;
	sceneLayoutInfo.pBindings = sceneBindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &sceneLayoutInfo, nil,
	                               &gs.sceneLayout) != VK_SUCCESS)
		return 0;

	VkDescriptorSetLayoutBinding textureBinding = {};
	textureBinding.binding = 0;
	textureBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	textureBinding.descriptorCount = 1;
	textureBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	VkDescriptorSetLayoutCreateInfo textureLayoutInfo = {};
	textureLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	textureLayoutInfo.bindingCount = 1;
	textureLayoutInfo.pBindings = &textureBinding;
	if(vkCreateDescriptorSetLayout(gvk.device, &textureLayoutInfo, nil,
	                               &gs.textureLayout) != VK_SUCCESS)
		return 0;

	// Bone matrices for the skin pipeline. Dynamic so a draw selects its block
	// with an offset instead of needing a descriptor set of its own.
	VkDescriptorSetLayoutBinding boneBinding = {};
	boneBinding.binding = 0;
	boneBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	boneBinding.descriptorCount = 1;
	boneBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

	VkDescriptorSetLayoutCreateInfo boneLayoutInfo = {};
	boneLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	boneLayoutInfo.bindingCount = 1;
	boneLayoutInfo.pBindings = &boneBinding;
	if(vkCreateDescriptorSetLayout(gvk.device, &boneLayoutInfo, nil,
	                               &gs.boneLayout) != VK_SUCCESS)
		return 0;

	// Set 3: vehicle env streak art, previous frame scene colour, generated
	// water normal map, directional sun shadow map (binding 3), and previous
	// half-res depth for PCVR depth-raymarched SSR (binding 4).
	VkDescriptorSetLayoutBinding envBindings[5] = {};
	envBindings[0].binding = 0;
	envBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	envBindings[0].descriptorCount = 1;
	envBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	for(uint32 i = 1; i < 5; ++i){
		envBindings[i] = envBindings[0];
		envBindings[i].binding = i;
	}

	VkDescriptorSetLayoutCreateInfo envLayoutInfo = {};
	envLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	envLayoutInfo.bindingCount = 5;
	envLayoutInfo.pBindings = envBindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &envLayoutInfo, nil,
	                               &gs.envLayout) != VK_SUCCESS)
		return 0;

	// Every pipeline declares all four sets so they can share one layout;
	// only the skin pipeline actually binds set 2, and set 3 is only read by
	// rw_world.frag's reflection block.
	const VkDescriptorSetLayout layouts[6] = {
		gs.sceneLayout, gs.textureLayout, gs.boneLayout, gs.envLayout, gs.textureLayout, gs.textureLayout
	};
	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	pushRange.size = sizeof(PushConstants);

	VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
	pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pipelineLayoutInfo.setLayoutCount = gvk.deviceProperties.limits.maxBoundDescriptorSets>=6?6:4;
	pipelineLayoutInfo.pSetLayouts = layouts;
	pipelineLayoutInfo.pushConstantRangeCount = 1;
	pipelineLayoutInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &pipelineLayoutInfo, nil,
	                          &gs.pipelineLayout) != VK_SUCCESS)
		return 0;

	VkDescriptorPoolSize poolSizes[4] = {};
	poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	poolSizes[0].descriptorCount = (4 + VEHICLE_MIRROR_COUNT)*NUM_FRAME_CONTEXTS;
	// +NUM_FRAME_CONTEXTS for optional bindless draw SSBO sets.
	poolSizes[3].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	poolSizes[3].descriptorCount = (4 + VEHICLE_MIRROR_COUNT + 1)*NUM_FRAME_CONTEXTS;
	poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	// +1 white, +5 per frame context for env/reflection/water/sun-shadow/envDepth set.
	poolSizes[1].descriptorCount =
		MAX_TEXTURE_DESCRIPTORS*NUM_FRAME_CONTEXTS + 1 +
		5*NUM_FRAME_CONTEXTS;
	poolSizes[2].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	poolSizes[2].descriptorCount = 2*NUM_FRAME_CONTEXTS;

	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	// Destroyed rasters return their sets via vkFreeDescriptorSets, which
	// requires this flag on the pool.
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
	poolInfo.maxSets =
		MAX_TEXTURE_DESCRIPTORS*NUM_FRAME_CONTEXTS + 16 + (4 + VEHICLE_MIRROR_COUNT)*NUM_FRAME_CONTEXTS;
	poolInfo.poolSizeCount = 4;
	poolInfo.pPoolSizes = poolSizes;
	if(vkCreateDescriptorPool(gvk.device, &poolInfo, nil, &gs.descriptorPool) != VK_SUCCESS)
		return 0;

	for(uint32 frame = 0; frame < NUM_FRAME_CONTEXTS; frame++){
		StateFrame &sf = gs.frames[frame];
		if(!createBuffer(sizeof(SceneData),
		                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &sf.sceneBuffer, &sf.sceneMemory))
			return 0;
		if(vkMapMemory(gvk.device, sf.sceneMemory, 0,
		               sizeof(SceneData), 0,
		               &sf.sceneMapped) != VK_SUCCESS)
			return 0;

		VkDescriptorSetAllocateInfo sceneSetInfo = {};
		sceneSetInfo.sType =
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		sceneSetInfo.descriptorPool = gs.descriptorPool;
		sceneSetInfo.descriptorSetCount = 1;
		sceneSetInfo.pSetLayouts = &gs.sceneLayout;
		if(vkAllocateDescriptorSets(gvk.device, &sceneSetInfo,
		                            &sf.sceneDescriptor) != VK_SUCCESS)
			return 0;

		if(!createBuffer(16*sizeof(uint32),
		                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &sf.coverageBuffer, &sf.coverageMemory))
			return 0;
		if(vkMapMemory(gvk.device, sf.coverageMemory, 0,
		               16*sizeof(uint32), 0,
		               (void**)&sf.coverageMapped) != VK_SUCCESS)
			return 0;
		memset(sf.coverageMapped, 0, 16*sizeof(uint32));

		VkDescriptorBufferInfo sceneBufferInfo =
			{ sf.sceneBuffer, 0, sizeof(SceneData) };
		VkDescriptorBufferInfo coverageBufferInfo =
			{ sf.coverageBuffer, 0, 16*sizeof(uint32) };
		VkWriteDescriptorSet sceneWrites[2] = {};
		sceneWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		sceneWrites[0].dstSet = sf.sceneDescriptor;
		sceneWrites[0].dstBinding = 0;
		sceneWrites[0].descriptorCount = 1;
		sceneWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		sceneWrites[0].pBufferInfo = &sceneBufferInfo;
		sceneWrites[1] = sceneWrites[0];
		sceneWrites[1].dstBinding = 1;
		sceneWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		sceneWrites[1].pBufferInfo = &coverageBufferInfo;
		vkUpdateDescriptorSets(gvk.device, 2, sceneWrites, 0, nil);
		// A distinct UBO is essential: editing the main mapped scene would
		// change every draw already recorded in this frame at submit time.
		for(auto &auxiliary : sf.auxiliaryScenes){
			if(!createBuffer(sizeof(SceneData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
			                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
			                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			                 &auxiliary.buffer, &auxiliary.memory) ||
			   vkMapMemory(gvk.device, auxiliary.memory, 0, sizeof(SceneData), 0,
			               &auxiliary.mapped) != VK_SUCCESS ||
			   vkAllocateDescriptorSets(gvk.device, &sceneSetInfo,
			                            &auxiliary.descriptor) != VK_SUCCESS)
				return 0;
			VkDescriptorBufferInfo auxiliaryInfo = { auxiliary.buffer, 0, sizeof(SceneData) };
			sceneWrites[0].dstSet = sceneWrites[1].dstSet = auxiliary.descriptor;
			sceneWrites[0].pBufferInfo = &auxiliaryInfo;
			vkUpdateDescriptorSets(gvk.device, 2, sceneWrites, 0, nil);
		}
	}

	gs.neoModules[0]=createModule(kNeo0Spv,sizeof(kNeo0Spv));
	gs.neoModules[1]=createModule(kNeo1Spv,sizeof(kNeo1Spv));
	gs.neoEarlyDepthModules[0]=createModule(kNeo0EarlyDepthSpv,sizeof(kNeo0EarlyDepthSpv));
	gs.neoEarlyDepthModules[1]=createModule(kNeo1EarlyDepthSpv,sizeof(kNeo1EarlyDepthSpv));
	if(!gs.neoModules[0] || !gs.neoModules[1] || !gs.neoEarlyDepthModules[0] || !gs.neoEarlyDepthModules[1]) return 0;
	gs.modules[SHADER_WORLD][0] = createModule(kWorldVertSpv, sizeof(kWorldVertSpv));
	gs.modules[SHADER_WORLD][1] = createModule(kWorldFragSpv, sizeof(kWorldFragSpv));
	gs.modules[SHADER_WORLD_INSTANCED][0] = createModule(kWorldInstancedVertSpv,sizeof(kWorldInstancedVertSpv));
	gs.modules[SHADER_WORLD_INSTANCED][1] = gs.modules[SHADER_WORLD][1];
	gs.modules[SHADER_WORLD_ARRAY][0] = createModule(kWorldArrayVertSpv, sizeof(kWorldArrayVertSpv));
	gs.modules[SHADER_WORLD_ARRAY][1] = createModule(kWorldArrayFragSpv, sizeof(kWorldArrayFragSpv));
	gs.modules[SHADER_WORLD_ARRAY_CROSS][0] = createModule(kWorldArrayCrossVertSpv, sizeof(kWorldArrayCrossVertSpv));
	gs.modules[SHADER_WORLD_ARRAY_CROSS][1] = createModule(kWorldArrayCrossFragSpv, sizeof(kWorldArrayCrossFragSpv));
	gs.modules[SHADER_WORLD_ARRAY_DUAL][0] = createModule(kWorldArrayDualVertSpv, sizeof(kWorldArrayDualVertSpv));
	gs.modules[SHADER_WORLD_ARRAY_DUAL][1] = createModule(kWorldArrayDualFragSpv, sizeof(kWorldArrayDualFragSpv));
	gs.worldNoEffectsModule = createModule(kWorldNoEffectsFragSpv,
		sizeof(kWorldNoEffectsFragSpv));
	if(gs.worldNoEffectsModule == VK_NULL_HANDLE)
		return 0;
	gs.worldEarlyDepthModule = createModule(kWorldEarlyDepthFragSpv,sizeof(kWorldEarlyDepthFragSpv));
	gs.worldEffectsEarlyDepthModule = createModule(kWorldEffectsEarlyDepthFragSpv,sizeof(kWorldEffectsEarlyDepthFragSpv));
	gs.modules[SHADER_IM2D][0] = createModule(kIm2DVertSpv, sizeof(kIm2DVertSpv));
	gs.modules[SHADER_IM2D][1] = createModule(kIm2DNoCoverageFragSpv,
		sizeof(kIm2DNoCoverageFragSpv));
	if(gvk.fragmentStoresAndAtomicsEnabled){
		gs.im2dCoverageModule = createModule(kIm2DFragSpv, sizeof(kIm2DFragSpv));
		if(gs.im2dCoverageModule == VK_NULL_HANDLE)
			return 0;
	}
	gs.modules[SHADER_IM3D][0] = createModule(kIm3DVertSpv, sizeof(kIm3DVertSpv));
	// im3d reuses the world fragment shader: same texturing, colour and fog.
	gs.modules[SHADER_IM3D][1] = gs.modules[SHADER_WORLD][1];
	gs.modules[SHADER_SKIN][0] = createModule(kSkinVertSpv, sizeof(kSkinVertSpv));
	// Skinning only changes where the vertex ends up, so the world fragment
	// shader applies unchanged here too.
	gs.modules[SHADER_SKIN][1] = gs.modules[SHADER_WORLD][1];

	// Vertex/index/immediate data and bone blocks are private to each frame
	// context, so the CPU never rewrites bytes an earlier submit still reads.
	for(uint32 frame = 0; frame < NUM_FRAME_CONTEXTS; frame++){
		StateFrame &sf = gs.frames[frame];
		if(!createBuffer(DYNAMIC_CAPACITY,
		                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
		                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
		                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &sf.dynamicBuffer, &sf.dynamicMemory))
			return 0;
		if(vkMapMemory(gvk.device, sf.dynamicMemory, 0,
		               DYNAMIC_CAPACITY, 0,
		               (void**)&sf.dynamicMapped) != VK_SUCCESS)
			return 0;
		sf.dynamicCapacity = DYNAMIC_CAPACITY;
		// Optional, private per-frame storage. Instancing must never consume
		// the shared immediate/bone stream or overwrite another submit's data.
		if(createBuffer(INSTANCE_CAPACITY,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
			VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			&sf.instanceBuffer,&sf.instanceMemory)){
			if(vkMapMemory(gvk.device,sf.instanceMemory,0,INSTANCE_CAPACITY,0,(void**)&sf.instanceMapped)!=VK_SUCCESS){
				vkDestroyBuffer(gvk.device,sf.instanceBuffer,nil);vkFreeMemory(gvk.device,sf.instanceMemory,nil);
				sf.instanceBuffer=VK_NULL_HANDLE;sf.instanceMemory=VK_NULL_HANDLE;sf.instanceMapped=nil;
			}
		}else{sf.instanceBuffer=VK_NULL_HANDLE;sf.instanceMemory=VK_NULL_HANDLE;sf.instanceMapped=nil;}

		VkDescriptorSetAllocateInfo boneSetInfo = {};
		boneSetInfo.sType =
			VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		boneSetInfo.descriptorPool = gs.descriptorPool;
		boneSetInfo.descriptorSetCount = 1;
		boneSetInfo.pSetLayouts = &gs.boneLayout;
		if(vkAllocateDescriptorSets(gvk.device, &boneSetInfo,
		                            &sf.boneDescriptor) != VK_SUCCESS)
			return 0;

		VkDescriptorBufferInfo boneBufferInfo = {
			sf.dynamicBuffer, 0,
			RW_MAX_BONES*12*sizeof(float32)
		};
		VkWriteDescriptorSet boneWrite = {};
		boneWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		boneWrite.dstSet = sf.boneDescriptor;
		boneWrite.dstBinding = 0;
		boneWrite.descriptorCount = 1;
		boneWrite.descriptorType =
			VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		boneWrite.pBufferInfo = &boneBufferInfo;
		vkUpdateDescriptorSets(gvk.device, 1, &boneWrite, 0, nil);
		if(createBuffer(CrossArrayCapacity,VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
		               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		               &sf.crossArrayBuffer,&sf.crossArrayMemory) &&
		   vkMapMemory(gvk.device,sf.crossArrayMemory,0,CrossArrayCapacity,0,
		               (void**)&sf.crossArrayMapped)==VK_SUCCESS &&
		   vkAllocateDescriptorSets(gvk.device,&boneSetInfo,&sf.crossArrayDescriptor)==VK_SUCCESS){
			VkDescriptorBufferInfo crossInfo={sf.crossArrayBuffer,0,CrossArrayUniformBytes};
			boneWrite.dstSet=sf.crossArrayDescriptor;
			boneWrite.pBufferInfo=&crossInfo;
			vkUpdateDescriptorSets(gvk.device,1,&boneWrite,0,nil);
		}
	}

	gs.boneAlignment = gvk.deviceProperties.limits.minUniformBufferOffsetAlignment;
	if(gs.boneAlignment == 0)
		gs.boneAlignment = 256;

	// Lazy-allocate the 256x256 procedural water normal map only when Modern Water
	// is enabled; ensureWaterNormalTexture() creates it on demand if toggled ON later.
	if(gvk.modernWater && !createWaterNormalTexture())
		return 0;
	if(!createWhiteTexture())
		return 0;
	if(!initSunShadowFallback())
		return 0;

	// Optional VK_EXT_descriptor_indexing bindless texture table (4096 slots,
	// UPDATE_AFTER_BIND + PARTIALLY_BOUND). Slot 0 is the fallback white view.
	gBindlessSlots.reset(BindlessSlotAllocator::kDefaultCapacity);
	gs.bindlessReady = 0;
	if(gvk.bindlessTexturesEnabled){
		VkDescriptorBindingFlagsEXT bindFlags =
			VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT_EXT |
			VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT_EXT;
		VkDescriptorSetLayoutBindingFlagsCreateInfoEXT flagsInfo = {};
		flagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO_EXT;
		flagsInfo.bindingCount = 1;
		flagsInfo.pBindingFlags = &bindFlags;

		VkDescriptorSetLayoutBinding bindlessBinding = {};
		bindlessBinding.binding = 0;
		bindlessBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		bindlessBinding.descriptorCount = BindlessSlotAllocator::kDefaultCapacity;
		bindlessBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

		VkDescriptorSetLayoutCreateInfo blLayoutInfo = {};
		blLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		blLayoutInfo.pNext = &flagsInfo;
		blLayoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT_EXT;
		blLayoutInfo.bindingCount = 1;
		blLayoutInfo.pBindings = &bindlessBinding;

		VkDescriptorPoolSize blPoolSize = {};
		blPoolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		blPoolSize.descriptorCount = BindlessSlotAllocator::kDefaultCapacity;

		VkDescriptorPoolCreateInfo blPoolInfo = {};
		blPoolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		blPoolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT_EXT;
		blPoolInfo.maxSets = 1;
		blPoolInfo.poolSizeCount = 1;
		blPoolInfo.pPoolSizes = &blPoolSize;

		if(vkCreateDescriptorSetLayout(gvk.device, &blLayoutInfo, nil, &gs.bindlessLayout) == VK_SUCCESS &&
		   vkCreateDescriptorPool(gvk.device, &blPoolInfo, nil, &gs.bindlessPool) == VK_SUCCESS){
			VkDescriptorSetAllocateInfo blAlloc = {};
			blAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
			blAlloc.descriptorPool = gs.bindlessPool;
			blAlloc.descriptorSetCount = 1;
			blAlloc.pSetLayouts = &gs.bindlessLayout;
			if(vkAllocateDescriptorSets(gvk.device, &blAlloc, &gs.bindlessSet) == VK_SUCCESS){
				VkDescriptorImageInfo whiteImg = {};
				whiteImg.sampler = getSampler(
					makeSamplerKey(Texture::LINEAR, Texture::WRAP, Texture::WRAP, 0),
					Texture::LINEAR, Texture::WRAP, Texture::WRAP);
				whiteImg.imageView = gs.whiteView;
				whiteImg.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				VkWriteDescriptorSet write = {};
				write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
				write.dstSet = gs.bindlessSet;
				write.dstBinding = 0;
				write.dstArrayElement = BindlessSlotAllocator::kFallbackSlot;
				write.descriptorCount = 1;
				write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
				write.pImageInfo = &whiteImg;
				vkUpdateDescriptorSets(gvk.device, 1, &write, 0, nil);
				gs.bindlessReady = 1;
				VKLOG("VK_EXT_descriptor_indexing bindless texture table ready (%u slots)",
				      BindlessSlotAllocator::kDefaultCapacity);
			}
		}
		if(!gs.bindlessReady){
			if(gs.bindlessPool) vkDestroyDescriptorPool(gvk.device, gs.bindlessPool, nil);
			if(gs.bindlessLayout) vkDestroyDescriptorSetLayout(gvk.device, gs.bindlessLayout, nil);
			gs.bindlessPool = VK_NULL_HANDLE;
			gs.bindlessLayout = VK_NULL_HANDLE;
			gs.bindlessSet = VK_NULL_HANDLE;
		}
	}

	// Bindless Multi-Draw Indirect static world path (3 descriptor sets:
	// Set 0 scene, Set 1 bindless samplers[4096], Set 2 BindlessDrawData SSBO).
	gs.bindlessWorldReady = 0;
	if(gs.bindlessReady && gvk.renderPass != VK_NULL_HANDLE){
		VkDescriptorSetLayoutBinding drawBinding = {};
		drawBinding.binding = 0;
		drawBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		drawBinding.descriptorCount = 1;
		drawBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
		VkDescriptorSetLayoutCreateInfo drawLayoutInfo = {};
		drawLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		drawLayoutInfo.bindingCount = 1;
		drawLayoutInfo.pBindings = &drawBinding;

		bool ok = vkCreateDescriptorSetLayout(gvk.device, &drawLayoutInfo, nil,
		                                      &gs.bindlessDrawLayout) == VK_SUCCESS;
		if(ok){
			const VkDescriptorSetLayout blLayouts[3] = {
				gs.sceneLayout, gs.bindlessLayout, gs.bindlessDrawLayout
			};
			VkPipelineLayoutCreateInfo blPipeLayoutInfo = {};
			blPipeLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
			blPipeLayoutInfo.setLayoutCount = 3;
			blPipeLayoutInfo.pSetLayouts = blLayouts;
			ok = vkCreatePipelineLayout(gvk.device, &blPipeLayoutInfo, nil,
			                            &gs.bindlessPipelineLayout) == VK_SUCCESS;
		}
		if(ok){
			gs.bindlessVertModule = createModule(kWorldBindlessVertSpv, sizeof(kWorldBindlessVertSpv));
			gs.bindlessFragModule = createModule(kWorldBindlessFragSpv, sizeof(kWorldBindlessFragSpv));
			ok = gs.bindlessVertModule != VK_NULL_HANDLE && gs.bindlessFragModule != VK_NULL_HANDLE;
		}
		const VkDeviceSize drawBufBytes = VkDeviceSize(kBindlessMaxDrawsPerFrame) * sizeof(BindlessDrawData);
		const VkDeviceSize indBufBytes = VkDeviceSize(kBindlessMaxDrawsPerFrame) * sizeof(VkDrawIndexedIndirectCommand);
		for(uint32 frame = 0; ok && frame < NUM_FRAME_CONTEXTS; frame++){
			StateFrame &sf = gs.frames[frame];
			void *drawMapped = nil;
			void *indMapped = nil;
			if(!createBuffer(drawBufBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
			                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			                 &sf.bindlessDrawBuffer, &sf.bindlessDrawMemory) ||
			   vkMapMemory(gvk.device, sf.bindlessDrawMemory, 0, drawBufBytes, 0, &drawMapped) != VK_SUCCESS ||
			   !createBuffer(indBufBytes, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
			                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			                 &sf.bindlessIndirectBuffer, &sf.bindlessIndirectMemory) ||
			   vkMapMemory(gvk.device, sf.bindlessIndirectMemory, 0, indBufBytes, 0, &indMapped) != VK_SUCCESS){
				ok = false;
				break;
			}
			sf.bindlessDrawMapped = static_cast<BindlessDrawData *>(drawMapped);
			sf.bindlessIndirectMapped = static_cast<VkDrawIndexedIndirectCommand *>(indMapped);
			sf.bindlessDrawCursor = 0;

			VkDescriptorSetAllocateInfo drawSetInfo = {};
			drawSetInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
			drawSetInfo.descriptorPool = gs.descriptorPool;
			drawSetInfo.descriptorSetCount = 1;
			drawSetInfo.pSetLayouts = &gs.bindlessDrawLayout;
			if(vkAllocateDescriptorSets(gvk.device, &drawSetInfo, &sf.bindlessDrawDescriptor) != VK_SUCCESS){
				ok = false;
				break;
			}
			VkDescriptorBufferInfo bufInfo = { sf.bindlessDrawBuffer, 0, drawBufBytes };
			VkWriteDescriptorSet write = {};
			write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			write.dstSet = sf.bindlessDrawDescriptor;
			write.dstBinding = 0;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			write.pBufferInfo = &bufInfo;
			vkUpdateDescriptorSets(gvk.device, 1, &write, 0, nil);
		}
		if(ok){
			VkPipelineShaderStageCreateInfo stages[2] = {};
			stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
			stages[0].module = gs.bindlessVertModule;
			stages[0].pName = "main";
			stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
			stages[1].module = gs.bindlessFragModule;
			stages[1].pName = "main";

			const VkVertexInputBindingDescription bindings[2] = {
				{ 0, sizeof(WorldPos), VK_VERTEX_INPUT_RATE_VERTEX },
				{ 1, sizeof(WorldAttrib), VK_VERTEX_INPUT_RATE_VERTEX }
			};
			const VkVertexInputAttributeDescription attrs[5] = {
				{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32)offsetof(WorldPos, position) },
				{ 1, 1, VK_FORMAT_R8G8B8A8_SNORM,   (uint32)offsetof(WorldAttrib, normal) },
				{ 2, 1, VK_FORMAT_R8G8B8A8_UNORM,   (uint32)offsetof(WorldAttrib, colour) },
				{ 3, 1, VK_FORMAT_R32G32_SFLOAT,    (uint32)offsetof(WorldAttrib, texCoord) },
				{ 8, 1, VK_FORMAT_R16G16_SFLOAT,    (uint32)offsetof(WorldAttrib, texCoord1) }
			};
			VkPipelineVertexInputStateCreateInfo vi = {};
			vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
			vi.vertexBindingDescriptionCount = 2;
			vi.pVertexBindingDescriptions = bindings;
			vi.vertexAttributeDescriptionCount = 5;
			vi.pVertexAttributeDescriptions = attrs;

			VkPipelineInputAssemblyStateCreateInfo ia = {};
			ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
			ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

			VkPipelineViewportStateCreateInfo vp = {};
			vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
			vp.viewportCount = 1;
			vp.scissorCount = 1;

			VkPipelineMultisampleStateCreateInfo ms = {};
			ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
			ms.rasterizationSamples = gvk.sceneSamples;

			VkPipelineDepthStencilStateCreateInfo ds = {};
			ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
			ds.depthTestEnable = VK_TRUE;
			ds.depthWriteEnable = VK_TRUE;
			ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

			VkPipelineColorBlendAttachmentState blendAtts[2] = {};
			blendAtts[0].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
			                              VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
			blendAtts[1].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
			VkPipelineColorBlendStateCreateInfo cb = {};
			cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
			cb.attachmentCount = gvk.sgsrMode != SGSR_OFF ? 2u : 1u;
			cb.pAttachments = blendAtts;

			const VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
			VkPipelineDynamicStateCreateInfo dyn = {};
			dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
			dyn.dynamicStateCount = 2;
			dyn.pDynamicStates = dynStates;

			for(int cull = 0; cull < 2 && ok; ++cull){
				VkPipelineRasterizationStateCreateInfo rs = {};
				rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
				rs.polygonMode = VK_POLYGON_MODE_FILL;
				rs.cullMode = cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
				rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
				rs.lineWidth = 1.0f;

				VkGraphicsPipelineCreateInfo pci = {};
				pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
				pci.stageCount = 2;
				pci.pStages = stages;
				pci.pVertexInputState = &vi;
				pci.pInputAssemblyState = &ia;
				pci.pViewportState = &vp;
				pci.pRasterizationState = &rs;
				pci.pMultisampleState = &ms;
				pci.pDepthStencilState = &ds;
				pci.pColorBlendState = &cb;
				pci.pDynamicState = &dyn;
				pci.layout = gs.bindlessPipelineLayout;
				pci.renderPass = gvk.renderPass;
				pci.subpass = 0;
				ok = vkCreateGraphicsPipelines(gvk.device, getPipelineCache(), 1, &pci, nil,
				                               &gs.bindlessWorldPipelines[cull]) == VK_SUCCESS;
			}
		}
		if(ok){
			gs.bindlessWorldReady = 1;
			VKLOG("Bindless MDI static world path ready (active=%d, multiDrawIndirect=%d, firstInstance=%d)",
			      getBindlessWorldEnabled() ? 1 : 0,
			      gvk.deviceFeatures.multiDrawIndirect ? 1 : 0,
			      gvk.deviceFeatures.drawIndirectFirstInstance ? 1 : 0);
		}
	}

	// Share driver compilation results between related variants and across launches.
	// Failure is nonfatal: VK_NULL_HANDLE or an empty cache preserves the old path.
	(void)getPipelineCache();
	gs.initialised = 1;

	// Build the pipelines here rather than on first use.
	//
	// Two reasons. A compile is slow, and doing it mid-frame costs a dropped
	// frame in the headset. More usefully right now: a compile that hangs is
	// then reproducible at startup over adb, instead of only once someone is
	// wearing the headset and the game has reached a menu.
	{
		RenderState saved = gstate;
		gstate.vertexAlphaEnabled = 0;
		gstate.srcBlend = BLENDSRCALPHA;
		gstate.dstBlend = BLENDINVSRCALPHA;
		gstate.zTestEnabled = 1;
		gstate.zWriteEnabled = 1;
		gstate.cullMode = CULLNONE;
		gstate.alphaTestFunction = ALPHAALWAYS;
		for(uint32 shader = 0; shader < SHADER_COUNT; shader++){
			VKLOG("warming shader %u", shader);
			getPipeline(shader, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
		}

		warmStandardPipelines();

		// Two extra Im2D pipelines reproduce the radar's depth mask. Warm them
		// before the first frame so opening the HUD never causes a dropped draw.
		setImmediate2DStrictDepth(1);
		gstate.vertexAlphaEnabled = 1;
		gstate.srcBlend = BLENDZERO;
		gstate.dstBlend = BLENDONE;
		gstate.zTestEnabled = 0;
		gstate.zWriteEnabled = 1;
		gstate.cullMode = CULLNONE;
		gstate.alphaTestFunction = ALPHAALWAYS;
		getPipeline(SHADER_IM2D, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);

		gstate.vertexAlphaEnabled = 0;
		gstate.srcBlend = BLENDSRCALPHA;
		gstate.dstBlend = BLENDINVSRCALPHA;
		gstate.zTestEnabled = 1;
		gstate.zWriteEnabled = 0;
		getPipeline(SHADER_IM2D, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
		setImmediate2DStrictDepth(0);

		gstate = saved;
		VKLOG("pipeline warm-up finished");
		savePipelineCache();
	}

	// Defaults that keep geometry visible before the game supplies anything.
	// A zeroed block means ambient 0 and no lights, which renders the world
	// black, and an identity-less im2dTransform collapses the HUD to a point.
	gs.scene.ambient[0] = gs.scene.ambient[1] = gs.scene.ambient[2] = 1.0f;
	gs.scene.ambient[3] = 1.0f;
	gs.scene.lightCount[0] = 0.0f;
	gs.scene.fogParams[3] = 0.0f;	// disabled
	gs.scene.im2dTransform[0] = gs.scene.im2dTransform[5] =
	gs.scene.im2dTransform[10] = gs.scene.im2dTransform[15] = 1.0f;

	VKLOG("pipeline state initialised");
	return 1;
}

bool32
ensureWaterNormalTexture(void)
{
	if(gs.waterView != VK_NULL_HANDLE)
		return 1;
	if(!gs.initialised || !gvk.device)
		return 0;
	return createWaterNormalTexture();
}

void
setPipelineCachePath(const char *path)
{
	if(path && path[0])
		gPipelineCachePath = path;
	else
		gPipelineCachePath.clear();
}

static std::unordered_map<const Texture *, Raster *> gNeoGlossCache;

void
invalidateNeoTextureCache(void)
{
	gNeoGlossCache.clear();
}

Raster *
findNeoGlossRaster(Texture *texture)
{
	if(!texture || !gvk.neoTextures)
		return nil;
	auto it = gNeoGlossCache.find(texture);
	if(it != gNeoGlossCache.end())
		return it->second;
	char name[64];
	snprintf(name, sizeof(name), "%s_gloss", texture->name);
	Texture *glossTex = gvk.neoTextures->find(name);
	Raster *raster = (glossTex && glossTex->raster) ? glossTex->raster : nil;
	gNeoGlossCache.emplace(texture, raster);
	return raster;
}

void
setMaxAnisotropy(float32 maxAniso)
{
	if(maxAniso < 1.0f) maxAniso = 1.0f;
	if(maxAniso > 16.0f) maxAniso = 16.0f;
	gvk.maxAnisotropy = maxAniso;
}

float32
getMaxAnisotropy(void)
{
	if(gvk.maxAnisotropy > 0.0f)
		return gvk.maxAnisotropy;
#if defined(__ANDROID__)
	return 4.0f;
#else
	return 16.0f;
#endif
}

VkPipelineCache
getPipelineCache(void)
{
	if(gs.pipelineCache != VK_NULL_HANDLE || gvk.device == VK_NULL_HANDLE)
		return gs.pipelineCache;
	std::vector<uint8_t> initialCacheBlob;
	bool loadedDiskCache = false;
	if(!gPipelineCachePath.empty() && readPipelineCacheFile(gPipelineCachePath.c_str(), initialCacheBlob)){
		if(validatePipelineCacheBlob(initialCacheBlob.data(), initialCacheBlob.size(),
		                             gvk.deviceProperties.vendorID,
		                             gvk.deviceProperties.deviceID,
		                             gvk.deviceProperties.pipelineCacheUUID)){
			loadedDiskCache = true;
		}else{
			VKLOG("discarding incompatible Vulkan pipeline cache on disk");
			initialCacheBlob.clear();
		}
	}
	VkPipelineCacheCreateInfo cacheInfo = {};
	cacheInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
	if(loadedDiskCache){
		cacheInfo.initialDataSize = initialCacheBlob.size();
		cacheInfo.pInitialData = initialCacheBlob.data();
	}
	if(vkCreatePipelineCache(gvk.device, &cacheInfo, nil, &gs.pipelineCache) != VK_SUCCESS){
		if(loadedDiskCache){
			cacheInfo.initialDataSize = 0;
			cacheInfo.pInitialData = nil;
			loadedDiskCache = false;
			if(vkCreatePipelineCache(gvk.device, &cacheInfo, nil, &gs.pipelineCache) != VK_SUCCESS){
				gs.pipelineCache = VK_NULL_HANDLE;
				VKERR("pipeline cache unavailable; using uncached creation");
			}
		}else{
			gs.pipelineCache = VK_NULL_HANDLE;
			VKERR("pipeline cache unavailable; using uncached creation");
		}
	}else if(loadedDiskCache){
		VKLOG("loaded Vulkan pipeline cache (%zu bytes)", initialCacheBlob.size());
	}
	return gs.pipelineCache;
}

void
savePipelineCache(void)
{
	if(gPipelineCachePath.empty() || !gvk.device || gs.pipelineCache == VK_NULL_HANDLE)
		return;
	size_t dataSize = 0;
	if(vkGetPipelineCacheData(gvk.device, gs.pipelineCache, &dataSize, nil) != VK_SUCCESS ||
	   dataSize < sizeof(PipelineCacheHeaderV1) || dataSize > kMaxPipelineCacheBytes)
		return;
	std::vector<uint8_t> blob(dataSize);
	if(vkGetPipelineCacheData(gvk.device, gs.pipelineCache, &dataSize, blob.data()) != VK_SUCCESS)
		return;
	if(writePipelineCacheFileAtomic(gPipelineCachePath.c_str(), blob.data(), dataSize))
		VKLOG("saved Vulkan pipeline cache (%zu bytes)", dataSize);
}

void
stateShutdown(void)
{
	invalidateNeoTextureCache();
	clearTextureDescriptorCache();
	if(!gs.initialised){
		if(gvk.device != VK_NULL_HANDLE && gs.pipelineCache != VK_NULL_HANDLE){
			savePipelineCache();
			vkDestroyPipelineCache(gvk.device, gs.pipelineCache, nil);
			gs.pipelineCache = VK_NULL_HANDLE;
		}
		return;
	}
	vkDeviceWaitIdle(gvk.device);
	clearStaticArrayGeometry();
	clearStaticArrayPages();

	for(size_t i = 0; i < gs.pipelines.size(); i++)
		vkDestroyPipeline(gvk.device, gs.pipelines[i].pipeline, nil);
	gs.pipelines.clear();
	pipelineMap.clear();
	pipelineDescMap.clear();
	memset(gs.pipelineL1, 0, sizeof(gs.pipelineL1));
	savePipelineCache();
	if(gs.pipelineCache) vkDestroyPipelineCache(gvk.device, gs.pipelineCache, nil);
	gs.pipelineCache = VK_NULL_HANDLE;
	if(gs.worldNoEffectsModule)
		vkDestroyShaderModule(gvk.device, gs.worldNoEffectsModule, nil);
	gs.worldNoEffectsModule = VK_NULL_HANDLE;
	if(gs.worldEarlyDepthModule)
		vkDestroyShaderModule(gvk.device,gs.worldEarlyDepthModule,nil);
	gs.worldEarlyDepthModule=VK_NULL_HANDLE;
	if(gs.worldEffectsEarlyDepthModule)
		vkDestroyShaderModule(gvk.device,gs.worldEffectsEarlyDepthModule,nil);
	gs.worldEffectsEarlyDepthModule=VK_NULL_HANDLE;
	for(auto &module:gs.neoModules){if(module) vkDestroyShaderModule(gvk.device,module,nil);module=VK_NULL_HANDLE;}
	for(auto &module:gs.neoEarlyDepthModules){if(module) vkDestroyShaderModule(gvk.device,module,nil);module=VK_NULL_HANDLE;}

	// SHADER_IM3D's fragment module aliases SHADER_WORLD's, so it must not be
	// destroyed twice.
	gs.modules[SHADER_IM3D][1] = VK_NULL_HANDLE;
	// Several variants share a fragment module -- im3d and skin both reuse the
	// world one -- so destroy each distinct handle exactly once. Walking the
	// array blindly hands the same handle to the driver more than once.
	for(int v = 0; v < SHADER_COUNT; v++)
		for(int s = 0; s < 2; s++){
			VkShaderModule module = gs.modules[v][s];
			if(module == VK_NULL_HANDLE)
				continue;
			vkDestroyShaderModule(gvk.device, module, nil);
			for(int ov = v; ov < SHADER_COUNT; ov++)
				for(int os = 0; os < 2; os++)
					if(gs.modules[ov][os] == module)
						gs.modules[ov][os] = VK_NULL_HANDLE;
		}

	// Over the whole table. It was sized 64 when the key only held a
	// filter and two address modes; the bias widened it to 512 and
	// this loop kept freeing the first sixty-four.
	for(uint32 i = 0; i < sizeof(gs.samplers)/sizeof(gs.samplers[0]); i++)
		if(gs.samplers[i])
			vkDestroySampler(gvk.device, gs.samplers[i], nil);

	if(gs.whiteView) vkDestroyImageView(gvk.device, gs.whiteView, nil);
	if(gs.whiteViewArray)
		vkDestroyImageView(gvk.device, gs.whiteViewArray, nil);
	if(gs.whiteImage) vkDestroyImage(gvk.device, gs.whiteImage, nil);
	if(gs.whiteMemory) vkFreeMemory(gvk.device, gs.whiteMemory, nil);
	if(gs.waterView) vkDestroyImageView(gvk.device, gs.waterView, nil);
	if(gs.waterImage) vkDestroyImage(gvk.device, gs.waterImage, nil);
	if(gs.waterMemory) vkFreeMemory(gvk.device, gs.waterMemory, nil);
	destroySunShadowResources();
	for(int i = 0; i < 2; ++i){
		if(gs.bindlessWorldPipelines[i])
			vkDestroyPipeline(gvk.device, gs.bindlessWorldPipelines[i], nil);
		gs.bindlessWorldPipelines[i] = VK_NULL_HANDLE;
	}
	if(gs.bindlessVertModule) vkDestroyShaderModule(gvk.device, gs.bindlessVertModule, nil);
	if(gs.bindlessFragModule) vkDestroyShaderModule(gvk.device, gs.bindlessFragModule, nil);
	if(gs.bindlessPipelineLayout) vkDestroyPipelineLayout(gvk.device, gs.bindlessPipelineLayout, nil);
	if(gs.bindlessDrawLayout) vkDestroyDescriptorSetLayout(gvk.device, gs.bindlessDrawLayout, nil);
	gs.bindlessVertModule = VK_NULL_HANDLE;
	gs.bindlessFragModule = VK_NULL_HANDLE;
	gs.bindlessPipelineLayout = VK_NULL_HANDLE;
	gs.bindlessDrawLayout = VK_NULL_HANDLE;
	gs.bindlessWorldReady = 0;
	if(gs.bindlessPool) vkDestroyDescriptorPool(gvk.device, gs.bindlessPool, nil);
	if(gs.bindlessLayout) vkDestroyDescriptorSetLayout(gvk.device, gs.bindlessLayout, nil);
	gs.bindlessPool = VK_NULL_HANDLE;
	gs.bindlessLayout = VK_NULL_HANDLE;
	gs.bindlessSet = VK_NULL_HANDLE;
	gs.bindlessReady = 0;
	gBindlessSlots.reset(BindlessSlotAllocator::kDefaultCapacity);
	if(gs.envLayout)
		vkDestroyDescriptorSetLayout(gvk.device, gs.envLayout, nil);

	if(gs.im2dCoverageModule)
		vkDestroyShaderModule(gvk.device, gs.im2dCoverageModule, nil);

	for(uint32 frame = 0; frame < NUM_FRAME_CONTEXTS; frame++){
		StateFrame &sf = gs.frames[frame];
		if(sf.bindlessDrawMapped) vkUnmapMemory(gvk.device, sf.bindlessDrawMemory);
		if(sf.bindlessDrawBuffer) vkDestroyBuffer(gvk.device, sf.bindlessDrawBuffer, nil);
		if(sf.bindlessDrawMemory) vkFreeMemory(gvk.device, sf.bindlessDrawMemory, nil);
		if(sf.bindlessIndirectMapped) vkUnmapMemory(gvk.device, sf.bindlessIndirectMemory);
		if(sf.bindlessIndirectBuffer) vkDestroyBuffer(gvk.device, sf.bindlessIndirectBuffer, nil);
		if(sf.bindlessIndirectMemory) vkFreeMemory(gvk.device, sf.bindlessIndirectMemory, nil);
		if(sf.crossArrayMapped) vkUnmapMemory(gvk.device,sf.crossArrayMemory);
		if(sf.crossArrayBuffer) vkDestroyBuffer(gvk.device,sf.crossArrayBuffer,nil);
		if(sf.crossArrayMemory) vkFreeMemory(gvk.device,sf.crossArrayMemory,nil);
		if(sf.instanceMapped)vkUnmapMemory(gvk.device,sf.instanceMemory);
		if(sf.instanceBuffer)vkDestroyBuffer(gvk.device,sf.instanceBuffer,nil);
		if(sf.instanceMemory)vkFreeMemory(gvk.device,sf.instanceMemory,nil);
		if(sf.dynamicMapped)
			vkUnmapMemory(gvk.device, sf.dynamicMemory);
		if(sf.dynamicBuffer)
			vkDestroyBuffer(gvk.device, sf.dynamicBuffer, nil);
		if(sf.dynamicMemory)
			vkFreeMemory(gvk.device, sf.dynamicMemory, nil);

		if(sf.sceneMapped)
			vkUnmapMemory(gvk.device, sf.sceneMemory);
		if(sf.sceneBuffer)
			vkDestroyBuffer(gvk.device, sf.sceneBuffer, nil);
		if(sf.sceneMemory)
			vkFreeMemory(gvk.device, sf.sceneMemory, nil);
		for(auto &auxiliary : sf.auxiliaryScenes){
			if(auxiliary.mapped) vkUnmapMemory(gvk.device, auxiliary.memory);
			if(auxiliary.buffer) vkDestroyBuffer(gvk.device, auxiliary.buffer, nil);
			if(auxiliary.memory) vkFreeMemory(gvk.device, auxiliary.memory, nil);
		}
		if(sf.coverageMapped)
			vkUnmapMemory(gvk.device, sf.coverageMemory);
		if(sf.coverageBuffer)
			vkDestroyBuffer(gvk.device, sf.coverageBuffer, nil);
		if(sf.coverageMemory)
			vkFreeMemory(gvk.device, sf.coverageMemory, nil);
	}

	if(gs.descriptorPool) vkDestroyDescriptorPool(gvk.device, gs.descriptorPool, nil);
	if(gs.pipelineLayout) vkDestroyPipelineLayout(gvk.device, gs.pipelineLayout, nil);
	if(gs.boneLayout) vkDestroyDescriptorSetLayout(gvk.device, gs.boneLayout, nil);
	if(gs.textureLayout) vkDestroyDescriptorSetLayout(gvk.device, gs.textureLayout, nil);
	if(gs.sceneLayout) vkDestroyDescriptorSetLayout(gvk.device, gs.sceneLayout, nil);

	gs = State{};
}

VkPipelineLayout
getPipelineLayout(void)
{
	return gs.pipelineLayout;
}

VkDescriptorSet
getSceneDescriptor(void)
{
	return gs.frames[gs.activeFrame].sceneDescriptor;
}

VkDescriptorSetLayout
getSceneLayout(void)
{
	return gs.sceneLayout;
}

bool32
isBindlessTexturesEnabled(void)
{
	return gs.bindlessReady ? 1 : 0;
}

bool32
isBindlessWorldReady(void)
{
	return gs.bindlessWorldReady ? 1 : 0;
}

VkPipeline
getBindlessWorldPipeline(bool backfaceCull)
{
	return gs.bindlessWorldPipelines[backfaceCull ? 1 : 0];
}

VkPipelineLayout
getBindlessPipelineLayout(void)
{
	return gs.bindlessPipelineLayout;
}

VkDescriptorSet
getBindlessTextureSet(void)
{
	return gs.bindlessSet;
}

VkDescriptorSet
getBindlessDrawDescriptor(void)
{
	return gs.frames[gs.activeFrame].bindlessDrawDescriptor;
}

bool32
allocateBindlessDrawBatch(uint32 count, BindlessDrawData **drawsOut,
                          VkDrawIndexedIndirectCommand **cmdsOut,
                          VkBuffer *indirectBufOut,
                          VkDeviceSize *indirectOffsetOut,
                          uint32 *firstInstanceOut)
{
	if(!gs.bindlessWorldReady || count == 0)
		return 0;
	StateFrame &sf = gs.frames[gs.activeFrame];
	if(!sf.bindlessDrawMapped || !sf.bindlessIndirectMapped ||
	   count > kBindlessMaxDrawsPerFrame ||
	   sf.bindlessDrawCursor > kBindlessMaxDrawsPerFrame - count)
		return 0;
	const uint32 start = sf.bindlessDrawCursor;
	sf.bindlessDrawCursor += count;
	*drawsOut = sf.bindlessDrawMapped + start;
	*cmdsOut = sf.bindlessIndirectMapped + start;
	*indirectBufOut = sf.bindlessIndirectBuffer;
	*indirectOffsetOut = VkDeviceSize(start) * sizeof(VkDrawIndexedIndirectCommand);
	*firstInstanceOut = start;
	return 1;
}

uint32
getBindlessTextureSlot(Raster *raster, uint32 filter, uint32 u, uint32 v)
{
	if(!gs.bindlessReady || raster == nil)
		return BindlessSlotAllocator::kFallbackSlot;
	if(raster->parent != nil)
		raster = raster->parent;
	VulkanRaster *native = PLUGINOFFSET(VulkanRaster, raster, nativeRasterOffset);
	if(native->view == VK_NULL_HANDLE)
		return BindlessSlotAllocator::kFallbackSlot;
	const uint32 samplerKey = makeSamplerKey(filter, u, v, 0);
	bool isNew = false;
	const uint32 slot = gBindlessSlots.acquire(
		static_cast<uint64_t>(reinterpret_cast<uintptr_t>(native)),
		samplerKey, isNew);
	if(isNew && slot != BindlessSlotAllocator::kFallbackSlot){
		VkDescriptorImageInfo imgInfo = {};
		imgInfo.sampler = getSampler(samplerKey, filter, u, v);
		imgInfo.imageView = native->view;
		imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		VkWriteDescriptorSet write = {};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = gs.bindlessSet;
		write.dstBinding = 0;
		write.dstArrayElement = slot;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &imgInfo;
		vkUpdateDescriptorSets(gvk.device, 1, &write, 0, nil);
	}
	return slot;
}

void
recycleBindlessSlots(const uint32 *slots, uint32 count)
{
	if(!slots || count == 0)
		return;
	std::vector<uint32_t> batch(slots, slots + count);
	gBindlessSlots.recycle(batch);
}

VkDescriptorSet
uploadPhysicalScopeScene(const SceneData &scene, int32 slot)
{
	auto &auxiliary = gs.frames[gs.activeFrame].auxiliaryScenes[slot];
	memcpy(auxiliary.mapped, &scene, sizeof(scene));
	return auxiliary.descriptor;
}

VkDescriptorSet
getBoneDescriptor(void)
{
	return gs.frames[gs.activeFrame].boneDescriptor;
}

VkDescriptorSetLayout
getBoneDescriptorLayout(void)
{
	return gs.boneLayout;
}

VkDescriptorSetLayout
getTextureDescriptorLayout(void)
{
	return gs.textureLayout;
}

VkDeviceSize
getBoneBlockAlignment(void)
{
	return gs.boneAlignment;
}

SceneData *
getSceneData(void)
{
	return &gs.scene;
}

void
setStateFrame(uint32 frame)
{
	gs.activeFrame = frame % NUM_FRAME_CONTEXTS;
}

void
uploadSceneData(void)
{
	flushStaticInstances();
	StateFrame &sf = gs.frames[gs.activeFrame];
	if(sf.sceneMapped != nil)
		memcpy(sf.sceneMapped, &gs.scene, sizeof(SceneData));
}

// The interface coverage this slot's frame accumulated -- its fence has just
// been waited, so the GPU atomics have landed -- then zeroed for reuse. Two
// frame contexts mean the mask describes the frame BEFORE the image the
// reflections sample; the interface holds still between adjacent frames, so
// the one-frame skew never shows.
void
readAndResetCoverage(uint32 out[16])
{
	StateFrame &sf = gs.frames[gs.activeFrame];
	if(sf.coverageMapped == nil){
		memset(out, 0, 16*sizeof(uint32));
		return;
	}
	memcpy(out, sf.coverageMapped, 16*sizeof(uint32));
	memset(sf.coverageMapped, 0, 16*sizeof(uint32));
}

static VkPipeline
findEffectsOffFallback(uint64 key)
{
	const uint64 effectBits = (uint64(1) << 22) | (uint64(1) << 23) | (uint64(1) << 24);
	if((key & effectBits) == 0)
		return VK_NULL_HANDLE;
	if((key & (uint64(1) << 23)) != 0)
		gvk.frames[gvk.activeFrame].reflectionCoverageComplete = 0;
	const uint64 baselineKey = key & ~effectBits;
	auto it = pipelineMap.find(baselineKey);
	return it != pipelineMap.end() ? it->second : VK_NULL_HANDLE;
}

static VkPipeline
getPipelineForKey(uint32 shader, VkPrimitiveTopology topology, uint64 key)
{
	if(!gs.initialised || shader >= SHADER_COUNT)
		return VK_NULL_HANDLE;
	if((shader==SHADER_WORLD_INSTANCED || shader==SHADER_WORLD_ARRAY ||
	    shader==SHADER_WORLD_ARRAY_CROSS || shader==SHADER_WORLD_ARRAY_DUAL) &&
	   (!gs.modules[shader][0] || !gs.modules[shader][1]))return VK_NULL_HANDLE;

	if(gs.lastPipelineValid && gs.lastPipelineKey == key)
		return gs.lastPipeline;

	auto &l1 = gs.pipelineL1[(key ^ (key >> 11) ^ (key >> 22)) & 63];
	if(l1.pipeline != VK_NULL_HANDLE && l1.key == key){
		gs.lastPipelineKey = key;
		gs.lastPipeline = l1.pipeline;
		gs.lastPipelineValid = 1;
		return l1.pipeline;
	}

	auto it = pipelineMap.find(key);
	if(it != pipelineMap.end()){
		gs.lastPipelineKey = key;
		gs.lastPipeline = it->second;
		gs.lastPipelineValid = 1;
		l1.key = key;
		l1.pipeline = it->second;
		return it->second;
	}

	// Never compile inside a render pass.
	//
	// vkCreateGraphicsPipelines does not return on this Adreno driver when it
	// is called while a command buffer is recording with an active render
	// pass. The same pipeline, same state, same shaders compiles in about 15 ms
	// at startup -- all 48 fixed-function combinations do -- so it is the
	// context that matters, not the pipeline.
	//
	// A miss during a frame therefore records the request and skips the draw.
	// beginFrame compiles it before opening the next render pass, so the state
	// costs one dropped draw the first time it is ever seen and is cached from
	// then on.
	if(gvk.inFrame){
		for(size_t i = 0; i < gs.pending.size(); i++)
			if(gs.pending[i].key == key)
				return findEffectsOffFallback(key);
		PendingPipeline pending;
		pending.key = key;
		pending.shader = shader;
		pending.topology = topology;
		pending.state = gstate;
		gs.pending.push_back(pending);
		return findEffectsOffFallback(key);
	}

	VK_CHECKPOINT("vk/createPipeline");
	VKLOG("compiling pipeline %zu (shader %u, topology %u, key %llu)",
	      gs.pipelines.size() + 1, shader, (unsigned)topology,
	      (unsigned long long)key);

	const bool32 alphaTest = gstate.alphaTestFunction != ALPHAALWAYS;
	const int32 constants[3] = { alphaTest ? 1 : 0,
        (key & (uint64(1) << 22)) != 0 ? 1 : 0,
        (key & (uint64(1) << 26)) != 0 ? 1 : 0 };
	VkSpecializationMapEntry specEntries[3] = {
		{ 0, 0, sizeof(int32) }, { 1, sizeof(int32), sizeof(int32) },
        { 2, 2*sizeof(int32), sizeof(int32) }
	};
	VkSpecializationInfo specInfo = {};
	specInfo.mapEntryCount = 3;
	specInfo.pMapEntries = specEntries;
	specInfo.dataSize = sizeof(constants);
	specInfo.pData = constants;

	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = gs.modules[shader][0];
	stages[0].pName = "main";
	stages[0].pSpecializationInfo = &specInfo;
	stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = gs.modules[shader][1];
	// Use the captured pipeline key, including cold-effects fallback keys,
	// rather than the current frame's settings. World, skin and Im3D share
	// this fragment interface; Im2D keeps its own coverage variants.
	if(shader != SHADER_IM2D && shader != SHADER_WORLD_ARRAY &&
	   shader != SHADER_WORLD_ARRAY_CROSS && shader != SHADER_WORLD_ARRAY_DUAL &&
	   (key & (uint64(1) << 22)) == 0)
		stages[1].module = gs.worldNoEffectsModule;
	if((key & (uint64(1) << 23)) != 0)
		stages[1].module = gs.im2dCoverageModule;
	if(key & (uint64(1)<<24)) stages[1].module=gs.neoModules[(key>>22)&1];
	const VkShaderModule preEarlyDepthModule = stages[1].module;
	bool earlyWorldDepth = false;
	const bool opaqueEarlyDepthEligible =
		(shader == SHADER_WORLD || shader == SHADER_WORLD_INSTANCED || shader == SHADER_SKIN) &&
		topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST &&
		!alphaTest && !gstate.vertexAlphaEnabled && gstate.zTestEnabled && gstate.zWriteEnabled &&
		!(key & (uint64(1) << 26));
	if(opaqueEarlyDepthEligible){
		if(gs.worldEarlyDepthModule && stages[1].module == gs.worldNoEffectsModule){
			stages[1].module = gs.worldEarlyDepthModule;
			earlyWorldDepth = true;
		}else if(gs.worldEffectsEarlyDepthModule && stages[1].module == gs.modules[SHADER_WORLD][1]){
			stages[1].module = gs.worldEffectsEarlyDepthModule;
			earlyWorldDepth = true;
		}else if(gs.neoEarlyDepthModules[0] && stages[1].module == gs.neoModules[0]){
			stages[1].module = gs.neoEarlyDepthModules[0];
			earlyWorldDepth = true;
		}else if(gs.neoEarlyDepthModules[1] && stages[1].module == gs.neoModules[1]){
			stages[1].module = gs.neoEarlyDepthModules[1];
			earlyWorldDepth = true;
		}
	}
	stages[1].pName = "main";
	stages[1].pSpecializationInfo = &specInfo;

	// Vertex layouts, one per shader variant.
	VkVertexInputBindingDescription vertexBindings[3] = {};
	uint32 bindingCount = 1;
	vertexBindings[0].binding = 0;
	vertexBindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

	VkVertexInputAttributeDescription attributes[9] = {};
	uint32 attributeCount = 0;

	if(shader == SHADER_WORLD || shader == SHADER_WORLD_INSTANCED){
		// Position-only Stream 0 (12 B) + packed shading attributes Stream 1 (20 B).
		vertexBindings[0].stride = sizeof(WorldPos);
		vertexBindings[1] = { 1, sizeof(WorldAttrib), VK_VERTEX_INPUT_RATE_VERTEX };
		bindingCount = 2;
		attributes[0] = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,
		                  (uint32)offsetof(WorldPos, position) };
		attributes[1] = { 1, 1, VK_FORMAT_R8G8B8A8_SNORM,
		                  (uint32)offsetof(WorldAttrib, normal) };
		attributes[2] = { 2, 1, VK_FORMAT_R8G8B8A8_UNORM,
		                  (uint32)offsetof(WorldAttrib, colour) };
		attributes[3] = { 3, 1, VK_FORMAT_R32G32_SFLOAT,
		                  (uint32)offsetof(WorldAttrib, texCoord) };
		attributes[4] = { 8, 1, VK_FORMAT_R16G16_SFLOAT,
		                  (uint32)offsetof(WorldAttrib, texCoord1) };
		attributeCount = 5;
		if(shader == SHADER_WORLD_INSTANCED){
			vertexBindings[2] = { 2, 64, VK_VERTEX_INPUT_RATE_INSTANCE };
			bindingCount = 3;
			for(uint32 column = 0; column < 4; ++column)
				attributes[5 + column] = { 4 + column, 2, VK_FORMAT_R32G32B32A32_SFLOAT, column * 16 };
			attributeCount = 9;
		}
	}else if(shader == SHADER_WORLD_ARRAY || shader == SHADER_WORLD_ARRAY_CROSS ||
	         shader == SHADER_WORLD_ARRAY_DUAL){
		const bool dualArray = (shader == SHADER_WORLD_ARRAY_DUAL);
		vertexBindings[0].stride = dualArray ? sizeof(WorldArrayDualVertex) : sizeof(WorldArrayVertex);
		attributes[0] = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,
		                  (uint32)offsetof(WorldArrayVertex, position) };
		attributes[1] = { 1, 0, VK_FORMAT_R8G8B8A8_SNORM,
		                  (uint32)offsetof(WorldArrayVertex, normal) };
		attributes[2] = { 2, 0, VK_FORMAT_R8G8B8A8_UNORM,
		                  (uint32)offsetof(WorldArrayVertex, colour) };
		attributes[3] = { 3, 0, VK_FORMAT_R32G32_SFLOAT,
		                  (uint32)offsetof(WorldArrayVertex, texCoord) };
		attributes[4] = { 4, 0, VK_FORMAT_R8G8B8A8_UNORM,
		                  (uint32)offsetof(WorldArrayVertex, materialColour) };
		attributes[5] = { 5, 0, VK_FORMAT_R16G16_SFLOAT,
		                  (uint32)offsetof(WorldArrayVertex, surface) };
		attributes[6] = { 6, 0, VK_FORMAT_R32_UINT,
		                  (uint32)offsetof(WorldArrayVertex, layer) };
		attributeCount = 7;
		if(dualArray){
			attributes[7] = { 8, 0, VK_FORMAT_R16G16_SFLOAT,
			                  (uint32)offsetof(WorldArrayDualVertex, texCoord1) };
			attributeCount = 8;
		}
	}else if(shader == SHADER_SKIN){
		vertexBindings[0].stride = sizeof(SkinVertex);
		attributes[0] = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,
		                  (uint32)offsetof(SkinVertex, position) };
		attributes[1] = { 1, 0, VK_FORMAT_R32G32B32_SFLOAT,
		                  (uint32)offsetof(SkinVertex, normal) };
		attributes[2] = { 2, 0, VK_FORMAT_R8G8B8A8_UNORM,
		                  (uint32)offsetof(SkinVertex, colour) };
		attributes[3] = { 3, 0, VK_FORMAT_R32G32_SFLOAT,
		                  (uint32)offsetof(SkinVertex, texCoord) };
		attributes[4] = { 4, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
		                  (uint32)offsetof(SkinVertex, weights) };
		// UINT, not UNORM: the shader indexes the bone array with these.
		attributes[5] = { 5, 0, VK_FORMAT_R8G8B8A8_UINT,
		                  (uint32)offsetof(SkinVertex, boneIndices) };
		attributeCount = 6;
	}else if(shader == SHADER_IM2D){
		vertexBindings[0].stride = sizeof(Im2DVertex);
		attributes[0] = { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
		                  (uint32)offsetof(Im2DVertex, x) };
		attributes[1] = { 1, 0, VK_FORMAT_R8G8B8A8_UNORM,
		                  (uint32)offsetof(Im2DVertex, color) };
		attributes[2] = { 2, 0, VK_FORMAT_R32G32_SFLOAT,
		                  (uint32)offsetof(Im2DVertex, u) };
		attributeCount = 3;
	}else{
		vertexBindings[0].stride = sizeof(Im3DVertex);
		attributes[0] = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT,
		                  (uint32)offsetof(Im3DVertex, position) };
		attributes[1] = { 1, 0, VK_FORMAT_R8G8B8A8_UNORM,
		                  (uint32)offsetof(Im3DVertex, color) };
		attributes[2] = { 2, 0, VK_FORMAT_R32G32_SFLOAT,
		                  (uint32)offsetof(Im3DVertex, u) };
		attributeCount = 3;
	}

	VkPipelineVertexInputStateCreateInfo vertexInput = {};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	vertexInput.vertexBindingDescriptionCount = bindingCount;
	vertexInput.pVertexBindingDescriptions = vertexBindings;
	vertexInput.vertexAttributeDescriptionCount = attributeCount;
	vertexInput.pVertexAttributeDescriptions = attributes;

	VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
	inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	inputAssembly.topology = topology;

	VkPipelineViewportStateCreateInfo viewportState = {};
	viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rasteriser = {};
	rasteriser.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rasteriser.polygonMode = VK_POLYGON_MODE_FILL;
	rasteriser.cullMode = shader == SHADER_IM2D ? VK_CULL_MODE_NONE
	                                            : cullMode(gstate.cullMode);
	// RenderWare winds counter-clockwise. The original CLOCKWISE choice here
	// was tuned by eye and looked plausible only because closed buildings
	// render near-identically inside out; what it actually did was cull every
	// road when seen from above and every wall facing the viewer, leaving
	// interiors visible. Counter-clockwise is the correct winding for this
	// projection.
	rasteriser.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rasteriser.lineWidth = 1.0f;
    if((key & (uint64(1)<<26)) && topology==VK_PRIMITIVE_TOPOLOGY_LINE_LIST){
        rasteriser.depthBiasEnable=VK_TRUE;
        rasteriser.depthBiasConstantFactor=-1.0f;
    }

	const bool monoPass = (key & (uint64(1) << 29)) != 0 && gvk.monoRenderPass != VK_NULL_HANDLE;

	VkPipelineMultisampleStateCreateInfo multisample = {};
	multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisample.rasterizationSamples = monoPass ? VK_SAMPLE_COUNT_1_BIT : gvk.sceneSamples;

	VkPipelineDepthStencilStateCreateInfo depthStencil = {};
	depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	depthStencil.depthTestEnable = gstate.zTestEnabled ? VK_TRUE : VK_FALSE;
	depthStencil.depthWriteEnable = gstate.zWriteEnabled ? VK_TRUE : VK_FALSE;
	depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

	if(shader == SHADER_IM2D){
		if((key & (uint64(1) << 21)) != 0){
			// The radar first writes its invisible outside-circle mask, then
			// draws equal-depth tiles with strict LESS so only the unmasked
			// circle survives.
			if(gstate.zWriteEnabled){
				// Vulkan suppresses depth writes whenever depth testing is
				// disabled. RenderWare requests test-off/write-on for the
				// invisible mask, so express that as an ALWAYS test.
				depthStencil.depthTestEnable = VK_TRUE;
				depthStencil.depthWriteEnable = VK_TRUE;
				depthStencil.depthCompareOp = VK_COMPARE_OP_ALWAYS;
			}else if(gstate.zTestEnabled){
				depthStencil.depthTestEnable = VK_TRUE;
				depthStencil.depthWriteEnable = VK_FALSE;
				depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
			}
		}else{
			// Regular HUD/fonts never write into the world depth buffer.
			depthStencil.depthWriteEnable = VK_FALSE;
		}
	}

	VkPipelineColorBlendAttachmentState blendAttachments[2] = {};
	VkPipelineColorBlendAttachmentState &blendAttachment = blendAttachments[0];
	const bool isPdaPunchHole = gstate.vertexAlphaEnabled &&
		gstate.srcBlend == BLENDZERO && gstate.dstBlend == BLENDZERO;
	blendAttachment.blendEnable = gstate.vertexAlphaEnabled ? VK_TRUE : VK_FALSE;
	blendAttachment.srcColorBlendFactor = blendFactor(gstate.srcBlend);
	blendAttachment.dstColorBlendFactor = blendFactor(gstate.dstBlend);
	blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
	// Preserve framebuffer alpha=1.0 across blended world effects (clouds,
	// particles, smoke, shadows, foliage) so enabling the OpenXR PDA underlay
	// projection alpha blend never darkens world effects outside the PDA screen.
	// Only the explicit PDA punch-hole (ZERO/ZERO) clears dst.a to 0.0; normal
	// Porter-Duff alpha (ONE / ONE_MINUS_SRC_ALPHA) keeps opaque dst.a=1.0 while
	// still allowing draws over the alpha=0 punch-hole to accumulate alpha.
	if(isPdaPunchHole){
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
	}else if(gstate.vertexAlphaEnabled && gstate.srcBlend == BLENDZERO){
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
	}else if(gstate.vertexAlphaEnabled){
		blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	}else{
		blendAttachment.srcAlphaBlendFactor = alphaBlendFactor(gstate.srcBlend);
		blendAttachment.dstAlphaBlendFactor = alphaBlendFactor(gstate.dstBlend);
	}
	blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
	// Opaque world/im2d meshes (trees, fences, signs, buildings, sky quads) can
	// carry tex.a < 1.0 without blending enabled; skip writing alpha on them in
	// the main stereo pass so dst.a stays 1.0, while SHADER_IM3D (VR hands/laser)
	// and SHADER_SKIN (outfit hands) still write alpha=1.0 over the PDA punch-hole.
	const bool preserveOpaqueAlpha = !gstate.vertexAlphaEnabled &&
		!monoPass && shader != SHADER_IM3D && shader != SHADER_SKIN;
	blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                                 VK_COLOR_COMPONENT_B_BIT |
	                                 (preserveOpaqueAlpha ? 0u : VK_COLOR_COMPONENT_A_BIT);
	// Dynamic vectors replace the pixel belonging to the nearest submitted
	// surface; colour blending must never mix velocities from two objects.
	blendAttachments[1].blendEnable = VK_FALSE;
	// Screen-space sprites (HUD, coronas, headlights, traffic lights) must not
	// touch the motion attachment at all. Their colour still composites into
	// attachment 0, while the world/object vector already stored underneath
	// survives unchanged. This avoids both rectangular masks and lost vehicle
	// vectors without any sentinel pixels.
	blendAttachments[1].colorWriteMask = shader == SHADER_IM2D ? 0 :
		(VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT);

	if(key & (uint64(1)<<25)){
        // Tested accumulation preserves the normal opaque/transparent depth rules.
        if(!(key & (uint64(1)<<27))){
            depthStencil.depthTestEnable=VK_FALSE;
            depthStencil.depthWriteEnable=VK_FALSE;
        }
        blendAttachment.blendEnable=VK_TRUE;
        blendAttachment.srcColorBlendFactor=VK_BLEND_FACTOR_ONE;
        blendAttachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
        blendAttachments[1].colorWriteMask=0;
    }
    if(key & (uint64(1)<<28)){
        blendAttachment.colorWriteMask=0;
        blendAttachments[1].colorWriteMask=0;
    }
    VkPipelineColorBlendStateCreateInfo colourBlend = {};
	colourBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	colourBlend.attachmentCount =
		(!monoPass && gvk.sgsrMode != SGSR_OFF) ? 2 : 1;
	colourBlend.pAttachments = blendAttachments;

	const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT,
	                                         VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dynamicState = {};
	dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamicState.dynamicStateCount = 2;
	dynamicState.pDynamicStates = dynamicStates;

	VkPipelineFragmentShadingRateStateCreateInfoKHR vrsState = {};
	vrsState.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
	vrsState.fragmentSize = { 1, 1 };
	vrsState.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
	vrsState.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR;

	VkGraphicsPipelineCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	info.pNext = (!monoPass && gvk.fragmentShadingRateEnabled) ? &vrsState : nil;
	info.stageCount = 2;
	info.pStages = stages;
	info.pVertexInputState = &vertexInput;
	info.pInputAssemblyState = &inputAssembly;
	info.pViewportState = &viewportState;
	info.pRasterizationState = &rasteriser;
	info.pMultisampleState = &multisample;
	info.pDepthStencilState = &depthStencil;
	info.pColorBlendState = &colourBlend;
	info.pDynamicState = &dynamicState;
	info.layout = gs.pipelineLayout;
	info.renderPass = monoPass ? gvk.monoRenderPass : gvk.renderPass;
	info.subpass = 0;

	PipelineEntry entry;
	entry.key = key;
	entry.pipeline = VK_NULL_HANDLE;
	VkResult created=vkCreateGraphicsPipelines(gvk.device,gs.pipelineCache,1,&info,nil,&entry.pipeline);
	if(created!=VK_SUCCESS && earlyWorldDepth){
		if(entry.pipeline) vkDestroyPipeline(gvk.device,entry.pipeline,nil);
		entry.pipeline=VK_NULL_HANDLE;
		stages[1].module=preEarlyDepthModule;
		created=vkCreateGraphicsPipelines(gvk.device,gs.pipelineCache,1,&info,nil,&entry.pipeline);
	}
	if(created!=VK_SUCCESS){
		VKERR("vkCreateGraphicsPipelines failed for key %llu",
		      (unsigned long long)key);
		return VK_NULL_HANDLE;
	}
	VK_CHECKPOINT("vk/pipelineReady");
	gs.pipelines.push_back(entry);
	pipelineMap[key] = entry.pipeline;
	if(!monoPass)
		pipelineDescMap[entry.pipeline] = { key, shader, topology, gstate };
	gs.lastPipelineKey = key;
	gs.lastPipeline = entry.pipeline;
	gs.lastPipelineValid = 1;
	auto &l1New = gs.pipelineL1[(key ^ (key >> 11) ^ (key >> 22)) & 63];
	l1New.key = key;
	l1New.pipeline = entry.pipeline;
	return entry.pipeline;
}

VkPipeline
getPipeline(uint32 shader, VkPrimitiveTopology topology)
{
	return getPipelineForKey(shader, topology, makePipelineKey(shader, topology));
}

VkPipeline
getMonoPipelineFor(VkPipeline stereoPipeline)
{
	if(stereoPipeline == VK_NULL_HANDLE)
		return VK_NULL_HANDLE;
	if(gvk.monoRenderPass == VK_NULL_HANDLE)
		return stereoPipeline;
	auto it = pipelineDescMap.find(stereoPipeline);
	if(it == pipelineDescMap.end())
		return VK_NULL_HANDLE;
	const StereoPipelineDesc &desc = it->second;
	const uint64 monoKey = desc.key | (uint64(1) << 29);
	auto cached = pipelineMap.find(monoKey);
	if(cached != pipelineMap.end())
		return cached->second;
	const RenderState saved = gstate;
	gstate = desc.state;
	const VkPipeline result = getPipelineForKey(desc.shader, desc.topology, monoKey);
	gstate = saved;
	return result;
}

void
compilePendingPipelines(FrameBeginStats *stats)
{
	if(gs.pending.empty() || gvk.inFrame)
		return;

	const RenderState saved = gstate;
	std::vector<PendingPipeline> work;
	work.swap(gs.pending);
	if(stats) stats->pipelineRequests = (uint32)work.size();
	for(size_t i = 0; i < work.size(); i++){
		gstate = work[i].state;
		const size_t before = gs.pipelines.size();
		const VkPipeline pipeline = getPipelineForKey(work[i].shader, work[i].topology, work[i].key);
		if(stats){
			stats->pipelinesCreated += (uint32)(gs.pipelines.size()-before);
			stats->pipelineFailures += pipeline == VK_NULL_HANDLE ? 1 : 0;
			stats->lastPipelineKey = work[i].key;
		}
	}
	// Also warm the core 1x mono auxiliary pipelines (wrist panels, mirrors, scope)
	// so offscreen targets render on frame 0 without mid-frame compilation drops.
	if(gvk.monoRenderPass != VK_NULL_HANDLE){
		const bool32 prevOffscreen = gvk.wristPanelOffscreen;
		gvk.wristPanelOffscreen = 1;
		for(int blend = 0; blend < 2; blend++)
		for(int alphaTest = 0; alphaTest < 2; alphaTest++){
			gstate.vertexAlphaEnabled = blend;
			gstate.zTestEnabled = blend ? 0 : 1;
			gstate.zWriteEnabled = blend ? 0 : 1;
			gstate.cullMode = CULLNONE;
			gstate.alphaTestFunction = alphaTest ? ALPHAGREATEREQUAL : ALPHAALWAYS;
			getPipeline(SHADER_IM2D, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
			getPipeline(SHADER_IM3D, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
			gstate.zTestEnabled = 1;
			gstate.zWriteEnabled = blend ? 0 : 1;
			gstate.cullMode = CULLBACK;
			getPipeline(SHADER_WORLD, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
			getPipeline(SHADER_SKIN, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
		}
		gvk.wristPanelOffscreen = prevOffscreen;
	}
	// Pre-warm sun shadow pipelines if sun shadows are enabled at startup so
	// the first outdoor frame does not hitch compiling shadow shader variants.
	prewarmSunShadowPipelines();
	gstate = saved;
}

void
freeTextureDescriptorSets(VkDescriptorSet *sets, uint32 count)
{
	if(gvk.device == VK_NULL_HANDLE || gs.descriptorPool == VK_NULL_HANDLE)
		return;
	VkDescriptorSet live[NUM_FRAME_CONTEXTS < 8 ? 8 : NUM_FRAME_CONTEXTS];
	uint32 n = 0;
	for(uint32 i = 0; i < count; i++){
		if(sets[i] == VK_NULL_HANDLE)
			continue;
		live[n++] = sets[i];
		sets[i] = VK_NULL_HANDLE;
		if(n == nelem(live)){
			vkFreeDescriptorSets(gvk.device, gs.descriptorPool, n, live);
			n = 0;
		}
	}
	if(n)
		vkFreeDescriptorSets(gvk.device, gs.descriptorPool, n, live);
}

void
retireRasterTextureDescriptors(VulkanRaster *native)
{
	invalidateStaticArrayRaster(native);
	if(gs.bindlessReady && native){
		std::vector<uint32> detached;
		gBindlessSlots.detachOwner(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(native)), detached);
		if(!detached.empty())
			retireBindlessSlots(detached.data(), static_cast<uint32>(detached.size()));
	}
	native->cachedDescriptorView = VK_NULL_HANDLE;
	native->cachedDescriptorSet = VK_NULL_HANDLE;
	native->cachedDescriptorKey = 0;
	auto found = textureDescriptors.find(native);
	if(found == textureDescriptors.end())
		return;
	// Retire against the current recording, or the last submission when
	// outside a frame. The same queue executes both frame slots in order, so
	// that fence also covers earlier users of these immutable sets.
	for(TextureDescriptorEntry &entry : found->second)
		retireTextureDescriptorSets(&entry.set, 1);
	textureDescriptors.erase(found);
}

namespace {

constexpr uint32 StaticArrayLayerLimit=64;
constexpr size_t StaticArrayUploadLimit=512*1024;
constexpr size_t StaticArrayPageLimit=StaticArrayBatch::MaxPages;

struct StaticTexturePage {
	VkImage image=VK_NULL_HANDLE;
	VkImageView view=VK_NULL_HANDLE;
	VkDeviceMemory memory=VK_NULL_HANDLE;
	uint32 width=0,height=0,layers=0,bytes=0,mipLevels=1;
	VkFormat format=VK_FORMAT_R8G8B8A8_UNORM;
	struct SamplerDescriptor {
		uint32 key;
		VkDescriptorSet set;
	};
	std::vector<SamplerDescriptor> descriptors;
	bool initialized=false;
	struct Slot {
		VulkanRaster *owner=nullptr;
		uint64 releasedFrame=0;
		uint64 lastReference=0;
		bool adjacentAdmitted=false;
	} slots[StaticArrayLayerLimit];
	StaticArrayBatch::DemandPageSearch demandSearch;
};

static bool matchesTextureShape(const StaticTexturePage &page,const StaticArrayTexture &texture)
{
	// Array pages match width, height, format, and mip chain length.
	// Sampling state lives in the descriptor, independently of the layers.
	return page.width==texture.width && page.height==texture.height &&
	       page.format==texture.format && page.mipLevels==texture.mipLevels;
}

static std::vector<StaticTexturePage> staticArrayPages;
static StaticArrayBatch::TexturePageBudget staticArrayBudget;
static size_t staticArrayUploadBytes=0;
static uint32 staticArrayPageAttempts=0,staticArrayUploads=0;
static uint32 staticArrayPageSizeRetries=0,staticArrayPageMemoryCacheHits=0;
static uint32 staticArrayDemandProbes=0,staticArrayDemandReplacements=0,staticArrayDemandUploadBytes=0;
static uint32 staticArrayDemandPageDeferrals=0;
static uint32 staticArrayAdjacentMisses=0,staticArrayAdjacentAdmissions=0;
static uint64 staticArrayFrame=1;
// A two-layer image's minimum allocation depends on its shape, not its sampler.
// Keep this device-local and bounded. The cache is cleared with the page pool.
static std::unordered_map<uint64_t,VkDeviceSize> staticArrayMinimumPageBytes;
struct LayerLocation { uint32 page,layer; };
static std::unordered_map<VulkanRaster*, std::vector<LayerLocation>> staticArrayLocations;
static StaticArrayBatch::ResidencyStats staticArrayResidency;

static void destroyStaticArrayPage(StaticTexturePage &page)
{
	for(auto &descriptor:page.descriptors) freeTextureDescriptorSets(&descriptor.set,1);
	if(page.view) vkDestroyImageView(gvk.device,page.view,nil);
	if(page.image) vkDestroyImage(gvk.device,page.image,nil);
	if(page.memory) vkFreeMemory(gvk.device,page.memory,nil);
}

static uint32 staticArrayFormatLayerBytes(uint32 width, uint32 height, VkFormat format)
{
	switch(format){
	case VK_FORMAT_ASTC_4x4_UNORM_BLOCK:
		return StaticArrayBatch::BlockLayerBytes(width, height, 4u, 4u, 16u);
	case VK_FORMAT_ASTC_6x6_UNORM_BLOCK:
		return StaticArrayBatch::BlockLayerBytes(width, height, 6u, 6u, 16u);
	case VK_FORMAT_ASTC_8x8_UNORM_BLOCK:
		return StaticArrayBatch::BlockLayerBytes(width, height, 8u, 8u, 16u);
	case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:
		return StaticArrayBatch::BlockLayerBytes(width, height, 4u, 4u, 8u);
	case VK_FORMAT_BC2_UNORM_BLOCK:
	case VK_FORMAT_BC3_UNORM_BLOCK:
	case VK_FORMAT_BC7_UNORM_BLOCK:
		return StaticArrayBatch::BlockLayerBytes(width, height, 4u, 4u, 16u);
	default:
		return StaticArrayBatch::LayerBytes(width, height, false);
	}
}

static StaticArrayBatch::Result createStaticArrayPage(const StaticArrayTexture &texture)
{
	using Result=StaticArrayBatch::Result;
	const bool small=StaticArrayBatch::TexturePageBudget::IsSmall(texture.width,texture.height);
	const auto countStatus=staticArrayBudget.CheckPageCount(small,(unsigned)staticArrayPages.size());
	if(countStatus!=Result::Ready) return countStatus;
	StaticTexturePage page;
	page.width=texture.width;
	page.height=texture.height;
	page.format=texture.format;
	page.mipLevels=texture.mipLevels > 0 ? texture.mipLevels : 1u;
	page.layers=gvk.deviceProperties.limits.maxImageArrayLayers;
	if(page.layers>StaticArrayLayerLimit) page.layers=StaticArrayLayerLimit;
	if(page.layers<2) return Result::LayerDeviceLimit;
	const auto remaining=staticArrayBudget.Remaining(small);
	uint32 layerBytes=staticArrayFormatLayerBytes(
		page.width,page.height,page.format);
	if(page.mipLevels>1)
		layerBytes = (layerBytes * 4u) / 3u + 64u;
	const uint32 memoryLayers=(uint32)(remaining/layerBytes);
	const uint32 pageMemoryLayers=(4*1024*1024)/layerBytes;
	if(page.layers>memoryLayers) page.layers=memoryLayers;
	if(page.layers>pageMemoryLayers) page.layers=pageMemoryLayers;
	if(page.layers<2) return staticArrayBudget.MemoryFailure(2*layerBytes);
	const uint64_t shape=(uint64_t(page.format)<<36)|(uint64_t(page.mipLevels & 0xFu)<<32)|(uint64_t(page.width)<<16)|page.height;
	const auto minimum=staticArrayMinimumPageBytes.find(shape);
	if(minimum!=staticArrayMinimumPageBytes.end() && minimum->second>remaining){
		++staticArrayPageMemoryCacheHits;
		return staticArrayBudget.MemoryFailure(minimum->second);
	}
	if(staticArrayPageAttempts>=4) return Result::PageCreationBudget;
	++staticArrayPageAttempts;
	uint32 largestPage=0;
	for(const auto &existing:staticArrayPages)
		if(matchesTextureShape(existing,texture) && largestPage<existing.layers)
			largestPage=existing.layers;
	page.layers=StaticArrayBatch::PageLayerTarget(largestPage,page.layers);
	staticArrayPages.reserve(StaticArrayPageLimit);

	VkImageCreateInfo image={VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	image.imageType=VK_IMAGE_TYPE_2D;
	image.format=page.format;
	image.extent={page.width,page.height,1};
	image.mipLevels=page.mipLevels;
	image.samples=VK_SAMPLE_COUNT_1_BIT;
	image.tiling=VK_IMAGE_TILING_OPTIMAL;
	image.usage=VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	VkMemoryRequirements requirements={};
	const auto fit=StaticArrayBatch::FitPageLayers(page.layers,[&](uint32 layers){
		image.arrayLayers=layers;
		if(vkCreateImage(gvk.device,&image,nil,&page.image)!=VK_SUCCESS) return Result::PageAllocation;
		vkGetImageMemoryRequirements(gvk.device,page.image,&requirements);
		if(requirements.size<=remaining) return Result::Ready;
		vkDestroyImage(gvk.device,page.image,nil);
		page.image=VK_NULL_HANDLE;
		if(layers>2) ++staticArrayPageSizeRetries;
		return Result::PageMemoryLimit;
	});
	if(fit!=Result::Ready){
		if(fit==Result::PageMemoryLimit){
			if(staticArrayMinimumPageBytes.size()<256)
				staticArrayMinimumPageBytes.emplace(shape,requirements.size);
			return staticArrayBudget.MemoryFailure(requirements.size);
		}
		return fit;
	}
	VkMemoryAllocateInfo allocation={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	allocation.allocationSize=requirements.size;
	if(!findMemoryType(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&allocation.memoryTypeIndex) ||
	   vkAllocateMemory(gvk.device,&allocation,nil,&page.memory)!=VK_SUCCESS ||
	   vkBindImageMemory(gvk.device,page.image,page.memory,0)!=VK_SUCCESS){
		destroyStaticArrayPage(page);
		return Result::PageAllocation;
	}
	VkImageViewCreateInfo view={VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
	view.image=page.image;
	view.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	view.format=image.format;
	view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,page.mipLevels,0,page.layers};
	if(vkCreateImageView(gvk.device,&view,nil,&page.view)!=VK_SUCCESS){
		destroyStaticArrayPage(page);
		return Result::PageAllocation;
	}
	page.bytes=(uint32)requirements.size;
	staticArrayPages.push_back(std::move(page));
	staticArrayBudget.Add(small,(uint32)requirements.size);
	return Result::Ready;
}

static VkDescriptorSet getStaticArrayPageDescriptor(StaticTexturePage &page,const StaticArrayTexture &texture)
{
	for(const auto &descriptor:page.descriptors)
		if(descriptor.key==texture.samplerKey) return descriptor.set;

	// Reserve before allocating the Vulkan set. Published sets are immutable
	// and survive as long as the page, including across in-flight frame slots.
	page.descriptors.reserve(page.descriptors.size()+1);
	VkDescriptorSet set=VK_NULL_HANDLE;
	VkDescriptorSetAllocateInfo descriptors={VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	descriptors.descriptorPool=gs.descriptorPool;
	descriptors.descriptorSetCount=1;
	descriptors.pSetLayouts=&gs.textureLayout;
	if(vkAllocateDescriptorSets(gvk.device,&descriptors,&set)!=VK_SUCCESS) return VK_NULL_HANDLE;
	VkDescriptorImageInfo descriptor={texture.sampler,page.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	VkWriteDescriptorSet write={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
	write.dstSet=set;
	write.descriptorCount=1;
	write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	write.pImageInfo=&descriptor;
	vkUpdateDescriptorSets(gvk.device,1,&write,0,nil);
	page.descriptors.push_back({texture.samplerKey,set});
	return set;
}

static VkImageMemoryBarrier arrayBarrier(VkImage image, uint32 layer, uint32 layers,
                                         VkImageLayout from, VkImageLayout to,
                                         VkAccessFlags source, VkAccessFlags destination,
                                         uint32 mipLevels = 1)
{
	VkImageMemoryBarrier barrier={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	barrier.srcAccessMask=source;
	barrier.dstAccessMask=destination;
	barrier.oldLayout=from;
	barrier.newLayout=to;
	barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
	barrier.image=image;
	barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,mipLevels,layer,layers};
	return barrier;
}

static bool uploadStaticArrayLayer(const StaticArrayTexture &texture, StaticTexturePage &page, uint32 layer)
{
	const VkCommandBuffer command=beginOneShot();
	if(!command) return false;
	constexpr auto sampled=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	constexpr auto transferSource=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	constexpr auto transferDestination=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	const uint32 levels = page.mipLevels > 0 ? page.mipLevels : 1u;
	if(!page.initialized){
		const auto initialize=arrayBarrier(page.image,0,page.layers,VK_IMAGE_LAYOUT_UNDEFINED,sampled,0,0,levels);
		vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
		                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nil,0,nil,1,&initialize);
	}
	const VkImageMemoryBarrier copyBarriers[]={
		arrayBarrier(texture.native->image,0,1,sampled,transferSource,
		             VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,levels),
		arrayBarrier(page.image,layer,1,sampled,transferDestination,VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,levels)
	};
	vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     0,0,nil,0,nil,2,copyBarriers);
	VkImageCopy regions[12] = {};
	const uint32 copyLevels = levels <= 12u ? levels : 12u;
	for(uint32 mip = 0; mip < copyLevels; ++mip){
		const uint32 mw = (page.width >> mip) > 0 ? (page.width >> mip) : 1u;
		const uint32 mh = (page.height >> mip) > 0 ? (page.height >> mip) : 1u;
		regions[mip] = {
			{VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1}, {},
			{VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1}, {},
			{mw, mh, 1}
		};
	}
	vkCmdCopyImage(command,texture.native->image,transferSource,page.image,transferDestination,copyLevels,regions);
	const VkImageMemoryBarrier sampleBarriers[]={
		arrayBarrier(texture.native->image,0,1,transferSource,sampled,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_SHADER_READ_BIT,levels),
		arrayBarrier(page.image,layer,1,transferDestination,sampled,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,levels)
	};
	vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
	                     0,0,nil,0,nil,2,sampleBarriers);
	if(!endOneShot(command)) return false;
	page.initialized=true;
	return true;
}

}

bool getStaticArrayTexture(Raster *raster,uint32 filter,uint32 u,uint32 v,StaticArrayTexture &out)
{
	if(!raster || raster->platform!=PLATFORM_VULKAN || (raster->type&0xF)!=Raster::TEXTURE ||
	   (raster->parent && raster->parent!=raster) ||
	   raster->width<=0 || raster->height<=0 ||
	   filter<Texture::NEAREST || filter>Texture::LINEARMIPLINEAR ||
	   u<Texture::WRAP || u>Texture::CLAMP || v<Texture::WRAP || v>Texture::CLAMP) return false;
	auto *native=PLUGINOFFSET(VulkanRaster,raster,nativeRasterOffset);
	const bool blockCompressed =
		native->format==VK_FORMAT_ASTC_4x4_UNORM_BLOCK ||
		native->format==VK_FORMAT_ASTC_6x6_UNORM_BLOCK ||
		native->format==VK_FORMAT_ASTC_8x8_UNORM_BLOCK ||
		native->format==VK_FORMAT_BC1_RGBA_UNORM_BLOCK ||
		native->format==VK_FORMAT_BC2_UNORM_BLOCK ||
		native->format==VK_FORMAT_BC3_UNORM_BLOCK ||
		native->format==VK_FORMAT_BC7_UNORM_BLOCK;
	const bool formatOk = native->format==VK_FORMAT_R8G8B8A8_UNORM || blockCompressed;
	// Allow up to 512x512 for block-compressed textures (ASTC 6x6 512x512 is ~118 KB,
	// smaller than uncompressed 256x256 RGBA8) so Original Xbox world textures batch cleanly.
	const int32 maxDim = blockCompressed ? 512 : 256;
	if(raster->width > maxDim || raster->height > maxDim) return false;
	if(!native->staticArrayCopySource || native->numLevels<1 || native->numLevels>12 ||
	   native->mipsPending || native->hasAlpha || !formatOk ||
	   !native->image || !native->view || native->lockedLevel>=0 ||
	   native->layout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return false;
	const uint32 key=makeSamplerKey(filter,u,v,0);
	const VkSampler sampler=getSampler(key,filter,u,v);
	if(!sampler) return false;
	out={native,(uint32)raster->width,(uint32)raster->height,key,sampler,native->format,(uint32)native->numLevels};
	return true;
}

StaticArrayLayer getStaticArrayLayer(const StaticArrayTexture &texture,uint32 preferredPage,bool residentOnly,
                                     const StaticArrayTexture *companion,uint32 adjacentPage)
{
	using Result=StaticArrayBatch::Result;
	bool preferred=preferredPage!=StaticArrayBatch::MaxPages;
	bool elsewhere=false;
	const uint32 cachedPage1=texture.native->cachedArrayPage;
	if(cachedPage1 && (!preferred || preferredPage==cachedPage1-1) &&
	   texture.native->cachedArraySamplerKey==texture.samplerKey &&
	   texture.native->cachedArrayDescriptor!=VK_NULL_HANDLE){
		const uint32 pageIdx=cachedPage1-1;
		auto &slot=staticArrayPages[pageIdx].slots[texture.native->cachedArrayLayer];
		slot.lastReference=staticArrayFrame;
		return {texture.native->cachedArrayDescriptor,texture.native->cachedArrayLayer,
		        Result::Ready,pageIdx,false,slot.adjacentAdmitted};
	}
	auto found=staticArrayLocations.find(texture.native);
	if(found!=staticArrayLocations.end()){
		for(const auto &location:found->second){
			if(preferred && preferredPage!=location.page){
				if(staticArrayResidency.sampled && matchesTextureShape(staticArrayPages[location.page],texture))
					elsewhere=true;
				continue;
			}
			auto &page=staticArrayPages[location.page];
			if(!matchesTextureShape(page,texture)) continue;
			const auto descriptor=getStaticArrayPageDescriptor(page,texture);
			if(!descriptor) return {VK_NULL_HANDLE,0,Result::PageAllocation};
			page.slots[location.layer].lastReference=staticArrayFrame;
			const bool isPrimary=&location==&found->second.front();
			if(!isPrimary || (texture.native->cachedArrayPage=location.page+1,
			                  texture.native->cachedArrayLayer=location.layer,
			                  texture.native->cachedArraySamplerKey=texture.samplerKey,
			                  texture.native->cachedArrayDescriptor=descriptor,false)){}
			return {descriptor,location.layer,Result::Ready,location.page,
			        staticArrayResidency.sampled && !isPrimary,
			        page.slots[location.layer].adjacentAdmitted};
		}
	}
	const bool demandShape=texture.width==texture.height && (texture.width==64 || texture.width==128);
	const bool alreadyResident=found!=staticArrayLocations.end() && !found->second.empty();
	const bool adjacent=residentOnly && !preferred && !alreadyResident && demandShape &&
		adjacentPage<staticArrayPages.size() && matchesTextureShape(staticArrayPages[adjacentPage],texture);
	if(adjacent){
		++staticArrayAdjacentMisses;
		if(texture.native->staticArrayAdjacentDemand.Observe(staticArrayFrame) && staticArrayAdjacentAdmissions<1){
			preferredPage=adjacentPage;
			preferred=true;
			residentOnly=false;
		}
	}
	const auto finishMiss=[&](StaticArrayLayer layer){
		if(staticArrayResidency.sampled)
			staticArrayResidency.Observe(texture.width,texture.height,elsewhere,
				residentOnly?StaticArrayBatch::ResidentOnlyMiss:unsigned(layer.result));
		return layer;
	};
	if(residentOnly) return finishMiss({VK_NULL_HANDLE,0,Result::PreferredPageFull});
	const size_t bytes=staticArrayFormatLayerBytes(
		texture.width,texture.height,texture.format);
	if(staticArrayUploads>=16 || staticArrayUploadBytes>=StaticArrayUploadLimit ||
	   bytes>StaticArrayUploadLimit-staticArrayUploadBytes)
		return finishMiss({VK_NULL_HANDLE,0,Result::TextureUploadBudget});
	const auto installLayer=[&](uint32 pageIndex,uint32 layer){
		auto &page=staticArrayPages[pageIndex];
		auto &slot=page.slots[layer];
		const auto descriptor=getStaticArrayPageDescriptor(page,texture);
		if(!descriptor) return StaticArrayLayer{VK_NULL_HANDLE,0,Result::PageAllocation};
		auto &locations=staticArrayLocations[texture.native];
		locations.reserve(locations.size()+1);
		// The caller has excluded slots referenced in this recording. Earlier
		// draws run on the same queue, and the layer upload waits for their reads.
		if(!uploadStaticArrayLayer(texture,page,layer))
			return StaticArrayLayer{VK_NULL_HANDLE,0,Result::TextureUpload};
		if(slot.owner){
			slot.owner->cachedArrayPage=0;
			slot.owner->cachedArrayDescriptor=VK_NULL_HANDLE;
			auto victim=staticArrayLocations.find(slot.owner);
			auto &oldLocations=victim->second;
			const auto old=std::find_if(oldLocations.begin(),oldLocations.end(),[&](const LayerLocation &loc){
				return loc.page==pageIndex && loc.layer==layer;
			});
			oldLocations.erase(old);
			if(oldLocations.empty()) staticArrayLocations.erase(victim);
			++staticArrayDemandReplacements;
			staticArrayDemandUploadBytes+=(uint32)bytes;
		}else{
			// A newly occupied slot may supply a candidate absent from the cache.
			page.demandSearch.Invalidate();
		}
		slot.owner=texture.native;
		slot.lastReference=staticArrayFrame;
		slot.adjacentAdmitted=adjacent;
		locations.push_back({pageIndex,layer});
		if(locations.size()==1){
			texture.native->cachedArrayPage=pageIndex+1;
			texture.native->cachedArrayLayer=layer;
			texture.native->cachedArraySamplerKey=texture.samplerKey;
			texture.native->cachedArrayDescriptor=descriptor;
		}
		texture.native->staticArrayDemand={};
		texture.native->staticArrayAdjacentDemand={};
		if(adjacent) ++staticArrayAdjacentAdmissions;
		staticArrayUploadBytes+=bytes;
		++staticArrayUploads;
		return StaticArrayLayer{descriptor,layer,Result::Ready,pageIndex,
		                        staticArrayResidency.sampled && elsewhere,adjacent};
	};
	Result allocationFailure=Result::PreferredPageFull;
	for(size_t pageIndex=0;pageIndex<=staticArrayPages.size();++pageIndex){
		if(pageIndex==staticArrayPages.size()){
			if(preferred) break;
			const auto result=createStaticArrayPage(texture);
			if(result!=Result::Ready){allocationFailure=result;break;}
		}
		auto &page=staticArrayPages[pageIndex];
		if((preferred && pageIndex!=preferredPage) || !matchesTextureShape(page,texture)) continue;
		for(uint32 layer=0;layer<page.layers;++layer){
			auto &slot=page.slots[layer];
			if(slot.owner || slot.releasedFrame==staticArrayFrame) continue;
			return finishMiss(installLayer((uint32)pageIndex,layer));
		}
	}
	const bool capacityLimited=allocationFailure==Result::PreferredPageFull ||
	                           allocationFailure==Result::PageMemoryLimit ||
	                           allocationFailure==Result::PageCountLimit ||
	                           allocationFailure==Result::SmallTextureReserve;
	if(capacityLimited && !alreadyResident && (preferred || companion) &&
	   demandShape && (adjacent || texture.native->staticArrayDemand.Observe(staticArrayFrame)) &&
	   staticArrayDemandReplacements<2){
		uint32 victimPage=StaticArrayBatch::MaxPages,victimLayer=0;
		uint64_t oldestReference=staticArrayFrame;
		const auto considerPage=[&](uint32 pageIndex){
			auto &page=staticArrayPages[pageIndex];
			if(!matchesTextureShape(page,texture)) return;
			const auto layer=page.demandSearch.Find(page.slots,page.layers,staticArrayFrame,
				companion?companion->native:nil,staticArrayDemandProbes,staticArrayDemandPageDeferrals);
			if(layer==StaticArrayBatch::DemandPageSearch::NoLayer ||
			   page.slots[layer].lastReference>=oldestReference) return;
			oldestReference=page.slots[layer].lastReference;
			victimPage=pageIndex;
			victimLayer=layer;
		};
		if(preferred && preferredPage<staticArrayPages.size()){
			considerPage(preferredPage);
		}else if(companion && companion->native==texture.native){
			for(uint32 i=0;i<staticArrayPages.size();++i) considerPage(i);
		}else if(companion){
			const auto placement=staticArrayLocations.find(companion->native);
			if(placement!=staticArrayLocations.end())
				for(const auto &location:placement->second) considerPage(location.page);
		}
		if(victimPage!=StaticArrayBatch::MaxPages)
			return finishMiss(installLayer(victimPage,victimLayer));
		auto &history=adjacent?texture.native->staticArrayAdjacentDemand:texture.native->staticArrayDemand;
		history.Defer(staticArrayFrame);
	}
	return finishMiss({VK_NULL_HANDLE,0,allocationFailure});
}

void invalidateStaticArrayRaster(VulkanRaster *native)
{
	if(!native->staticArrayCopySource) return;
	native->cachedArrayPage=0;
	native->cachedArrayDescriptor=VK_NULL_HANDLE;
	native->staticArrayDemand={};
	native->staticArrayAdjacentDemand={};
	auto found=staticArrayLocations.find(native);
	if(found==staticArrayLocations.end()) return;
	// This frame's upload buffers run before ALL of its draws. Keep old
	// contents until the next recording even if the raster has been replaced.
	for(const auto &location:found->second){
		auto &slot=staticArrayPages[location.page].slots[location.layer];
		slot.owner=nullptr;
		slot.releasedFrame=staticArrayFrame;
	}
	staticArrayLocations.erase(found);
}

void syncStaticArrayRasterUpload(VulkanRaster *native,VkCommandBuffer command)
{
	const auto found=staticArrayLocations.find(native);
	if(found==staticArrayLocations.end()) return;
	// This is the original texture's upload command. Mirror the same bytes
	// before submission so draws recorded earlier in this frame see the same
	// updated texels through either descriptor.
	constexpr auto sampled=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	constexpr auto destination=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	for(const auto &location:found->second){
		const auto &page=staticArrayPages[location.page];
		if(page.mipLevels>1){
			invalidateStaticArrayRaster(native);
			return;
		}
		const auto writable=arrayBarrier(page.image,location.layer,1,sampled,destination,
		                                 VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
		vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
		                     0,0,nil,0,nil,1,&writable);
		VkBufferImageCopy copy={};
		copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,location.layer,1};
		copy.imageExtent={page.width,page.height,1};
		vkCmdCopyBufferToImage(command,native->stagingBuffer,page.image,destination,1,&copy);
		staticArrayUploadBytes+=staticArrayFormatLayerBytes(
			page.width,page.height,page.format);
		const auto readable=arrayBarrier(page.image,location.layer,1,destination,sampled,
		                                 VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
		vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		                     0,0,nil,0,nil,1,&readable);
	}
}

void clearStaticArrayPages(void)
{
	for(auto &kv:staticArrayLocations){
		if(kv.first){
			kv.first->cachedArrayPage=0;
			kv.first->cachedArrayDescriptor=VK_NULL_HANDLE;
		}
	}
	for(auto &page:staticArrayPages) destroyStaticArrayPage(page);
	staticArrayPages.clear();
	staticArrayLocations.clear();
	staticArrayMinimumPageBytes.clear();
	staticArrayBudget={};
}

void resetStaticArrayFrame(void)
{
	++staticArrayFrame;
	staticArrayUploadBytes=0;
	staticArrayPageAttempts=staticArrayUploads=0;
	staticArrayPageSizeRetries=staticArrayPageMemoryCacheHits=0;
	staticArrayDemandProbes=staticArrayDemandReplacements=staticArrayDemandUploadBytes=0;
	staticArrayDemandPageDeferrals=0;
	staticArrayAdjacentMisses=staticArrayAdjacentAdmissions=0;
	resetStaticArrayGeometryFrame();
}

void getStaticArrayPageStats(StaticArrayBatch::Stats &stats)
{
	stats.pageBytes=staticArrayBudget.bytes;
	stats.pageUploadBytes=(uint32)staticArrayUploadBytes;
	stats.pageSizeRetries=staticArrayPageSizeRetries;
	stats.pageMemoryCacheHits=staticArrayPageMemoryCacheHits;
	stats.demandProbes=staticArrayDemandProbes;
	stats.demandReplacements=staticArrayDemandReplacements;
	stats.demandUploadBytes=staticArrayDemandUploadBytes;
	stats.demandPageDeferrals=staticArrayDemandPageDeferrals;
	stats.adjacentMisses=staticArrayAdjacentMisses;
	stats.adjacentAdmissions=staticArrayAdjacentAdmissions;
}

void getStaticArrayOccupancy(StaticArrayBatch::Occupancy &out)
{
	out.sampled=true;
	out.count=0;
	for(const auto &page:staticArrayPages){
		auto &sample=out.pages[out.count++];
		sample={page.width,page.height,StaticArrayBatch::SharedPageSamplerKey,page.layers,0,0,page.bytes};
		for(uint32 i=0;i<page.layers;++i){
			const auto &slot=page.slots[i];
			if(slot.owner) ++sample.live;
			else if(slot.releasedFrame==staticArrayFrame) ++sample.held;
		}
	}
	// The first location is the primary copy for this raster. Additional
	// locations are physical replicas. Sampler descriptors share each copy.
	for(const auto &entry:staticArrayLocations)
		for(size_t i=1;i<entry.second.size();++i)
			++out.pages[entry.second[i].page].duplicateLayers;
}

void setStaticArrayResidencySampling(bool enabled)
{
	staticArrayResidency.sampled=enabled;
	staticArrayResidency.count=0;
	staticArrayResidency.overflow=0;
}

void getStaticArrayResidencyStats(StaticArrayBatch::ResidencyStats &out)
{
	out=staticArrayResidency;
}

VkImageView getFallbackTextureView(void) { return gs.whiteView; }
bool isFallbackTextureDescriptor(VkDescriptorSet set) { return !set || set==gs.whiteDescriptor; }

VkDescriptorSet
getTextureDescriptor(Raster *raster)
{
	if(raster == nil)
		return gs.whiteDescriptor;

	VulkanRaster *native = PLUGINOFFSET(VulkanRaster, raster, nativeRasterOffset);
	if(native->view == VK_NULL_HANDLE){
		// Substituting white is only harmless for untextured geometry. Under
		// a multiplicative blend -- shadows use dst*(1-src) -- white turns the
		// whole quad black, so a missing texture shows up as a hard silhouette
		// rather than as something obviously untextured. Say so once.
		static int32 reported = 0;
		if(reported++ < 8)
			VKERR("texture raster %dx%d has no image; drawing white",
			      raster->width, raster->height);
		return gs.whiteDescriptor;
	}

	const uint32 key = makeSamplerKey(gstate.textureFilter,
	                                  gstate.textureAddressU,
	                                  gstate.textureAddressV,
	                                  gstate.mipLodBias);
	if(native->cachedDescriptorSet != VK_NULL_HANDLE &&
	   native->cachedDescriptorView == native->view &&
	   native->cachedDescriptorKey == key)
		return native->cachedDescriptorSet;

	auto &entries = textureDescriptors[native];
	for(const TextureDescriptorEntry &entry : entries)
		if(entry.view == native->view && entry.samplerKey == key){
			native->cachedDescriptorView = native->view;
			native->cachedDescriptorKey = key;
			native->cachedDescriptorSet = entry.set;
			return entry.set;
		}

	VkDescriptorSet set = VK_NULL_HANDLE;
	VkDescriptorSetAllocateInfo setInfo = {};
	setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	setInfo.descriptorPool = gs.descriptorPool;
	setInfo.descriptorSetCount = 1;
	setInfo.pSetLayouts = &gs.textureLayout;
	if(vkAllocateDescriptorSets(gvk.device, &setInfo, &set) != VK_SUCCESS){
		VKERR("descriptor pool exhausted (%u texture sets)",
		      MAX_TEXTURE_DESCRIPTORS*NUM_FRAME_CONTEXTS);
		return gs.whiteDescriptor;
	}

	VkDescriptorImageInfo imageDescriptor = {};
	imageDescriptor.sampler = getSampler(key, gstate.textureFilter,
	                                     gstate.textureAddressU,
	                                     gstate.textureAddressV);
	imageDescriptor.imageView = native->view;
	imageDescriptor.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

	VkWriteDescriptorSet write = {};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = set;
	write.dstBinding = 0;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	write.pImageInfo = &imageDescriptor;
	vkUpdateDescriptorSets(gvk.device, 1, &write, 0, nil);

	// Publish only after the sole write. Never update a cached set, even if
	// another draw or frame requests a different sampler for this raster.
	entries.push_back({ native->view, key, set });
	native->cachedDescriptorView = native->view;
	native->cachedDescriptorKey = key;
	native->cachedDescriptorSet = set;
	return set;
}

// Set 3 for the frame: the vehicle env streak texture (white until a vehicle
// with one has drawn) and the previous frame's scene colour (a white array
// pixel before the first frame exists). Rewriting is safe here because the
// slot's fence was waited in beginFrame before this runs.
void
bindEnvironmentDescriptor(VkCommandBuffer commandBuffer,
                          VkImageView previousScene,
                          VkImageView previousHalfDepth)
{
	flushStaticInstances();
	if(!worldEffectsActive())
		return;
	const VkDescriptorSet set = gs.envDescriptors[gs.activeFrame];
	if(set == VK_NULL_HANDLE)
		return;

	VkImageView streakView = gs.whiteView;
	if(gvk.envRaster != nil){
		VulkanRaster *native = PLUGINOFFSET(VulkanRaster, gvk.envRaster,
		                                    nativeRasterOffset);
		if(native->view != VK_NULL_HANDLE)
			streakView = native->view;
	}

	VkDescriptorImageInfo images[5] = {};
	images[0].sampler = getSampler(makeSamplerKey(Texture::LINEAR,
	                                              Texture::WRAP,
	                                              Texture::WRAP, 0),
	                               Texture::LINEAR,
	                               Texture::WRAP, Texture::WRAP);
	images[0].imageView = streakView;
	images[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	images[1].sampler = getSampler(makeSamplerKey(Texture::LINEAR,
	                                              Texture::CLAMP,
	                                              Texture::CLAMP, 0),
	                               Texture::LINEAR,
	                               Texture::CLAMP, Texture::CLAMP);
	images[1].imageView = previousScene != VK_NULL_HANDLE ?
		previousScene : gs.whiteViewArray;
	images[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	// The water normal map wants the mip chain, hence trilinear.
	images[2].sampler = getSampler(makeSamplerKey(Texture::LINEARMIPLINEAR,
	                                              Texture::WRAP,
	                                              Texture::WRAP, 0),
	                               Texture::LINEARMIPLINEAR,
	                               Texture::WRAP, Texture::WRAP);
	images[2].imageView = gs.waterView != VK_NULL_HANDLE ?
		gs.waterView : gs.whiteView;
	images[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	// Directional sun shadow map (1x1 D16 array fallback when sun shadows are off).
	images[3].sampler = getSunShadowSampler();
	images[3].imageView = getSunShadowView();
	images[3].imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	// Previous half-res resolved depth for PCVR depth-raymarched SSR.
	images[4].sampler = getSampler(makeSamplerKey(Texture::NEAREST,
	                                              Texture::CLAMP,
	                                              Texture::CLAMP, 0),
	                               Texture::NEAREST,
	                               Texture::CLAMP, Texture::CLAMP);
	VkImageView depthFallback = getEnvDepthFallbackView();
	images[4].imageView = previousHalfDepth != VK_NULL_HANDLE ?
		previousHalfDepth : (depthFallback != VK_NULL_HANDLE ? depthFallback : gs.whiteViewArray);
	images[4].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

	VkWriteDescriptorSet writes[5] = {};
	for(uint32 i = 0; i < 5; i++){
		writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[i].dstSet = set;
		writes[i].dstBinding = i;
		writes[i].descriptorCount = 1;
		writes[i].descriptorType =
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[i].pImageInfo = &images[i];
	}
	vkUpdateDescriptorSets(gvk.device, 5, writes, 0, nil);
	vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        gs.pipelineLayout, 3, 1, &set, 0, nil);
}

void
rebindEnvironmentDescriptor(VkCommandBuffer commandBuffer)
{
	// Multiview subpasses invalidate graphics bindings. Rebind the existing
	// set, without rewriting descriptors referenced by the main scene.
	if(worldEffectsActive()){
		const VkDescriptorSet set = gs.envDescriptors[gs.activeFrame];
		vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
			gs.pipelineLayout, 3, 1, &set, 0, nil);
	}
}

bool32
allocateDynamicWithTail(VkDeviceSize advanceSize, VkDeviceSize minTailSize,
                        VkDeviceSize alignment, VkBuffer *bufferOut,
                        VkDeviceSize *offsetOut, void **mappedOut)
{
	if(!gs.initialised || advanceSize == 0)
		return 0;
	if(alignment == 0)
		alignment = 4;

	StateFrame &sf = gs.frames[gs.activeFrame];
	VkDeviceSize offset = (sf.dynamicOffset + alignment - 1) & ~(alignment - 1);
	const VkDeviceSize required = advanceSize > minTailSize ? advanceSize : minTailSize;
	if(offset + required > sf.dynamicCapacity){
		if(!sf.dynamicOverflowReported){
			VKERR("dynamic buffer exhausted at %llu bytes; immediate-mode "
			      "geometry will be dropped this frame",
			      (unsigned long long)sf.dynamicCapacity);
			sf.dynamicOverflowReported = 1;
		}
		return 0;
	}

	*bufferOut = sf.dynamicBuffer;
	*offsetOut = offset;
	*mappedOut = sf.dynamicMapped + offset;
	sf.dynamicOffset = offset + advanceSize;
	return 1;
}

bool32
allocateDynamic(VkDeviceSize size, VkDeviceSize alignment, VkBuffer *bufferOut,
                VkDeviceSize *offsetOut, void **mappedOut)
{
	return allocateDynamicWithTail(size, size, alignment, bufferOut, offsetOut, mappedOut);
}

bool32
allocateStaticInstanceTransforms(unsigned count,VkBuffer *buffer,VkDeviceSize *offset,void **mapped)
{
	StateFrame &sf=gs.frames[gs.activeFrame];
	const VkDeviceSize size=VkDeviceSize(count)*64;
	if(!count || count>StaticInstances::MaxInstances || !sf.instanceMapped ||
		sf.instanceOffset>INSTANCE_CAPACITY-size)return 0;
	*buffer=sf.instanceBuffer;*offset=sf.instanceOffset;*mapped=sf.instanceMapped+sf.instanceOffset;
	sf.instanceOffset+=size;return 1;
}

void
resetDynamic(void)
{
	resetStaticArrayFrame();
	StateFrame &sf = gs.frames[gs.activeFrame];
	sf.dynamicOffset = 0;
	sf.instanceOffset = 0;
	sf.crossArrayCursor = {};
	sf.bindlessDrawCursor = 0;
	sf.dynamicOverflowReported = 0;
}

bool allocateCrossArrayStream(unsigned count,CrossArrayStream &out)
{
	auto &frame=gs.frames[gs.activeFrame];
	if(!frame.crossArrayDescriptor || !frame.crossArrayMapped) return false;
	const uint32 stride=(uint32)((CrossArrayUniformBytes+gs.boneAlignment-1)/gs.boneAlignment*gs.boneAlignment);
	if(!frame.crossArrayCursor.Allocate(count,stride,CrossArrayCapacity,out.pageOffset,out.firstObject)) return false;
	out.descriptor=frame.crossArrayDescriptor;
	out.mapped=frame.crossArrayMapped+out.pageOffset+out.firstObject*sizeof(CrossArrayObject);
	return true;
}

}
}

#endif
