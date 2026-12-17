#include "DebugVisualization.h"
#include "VehicleAlphaPolicy.h"
#include "UniformAlphaPolicy.h"
#include "NeoRim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <math.h>
#include <chrono>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "../rwbase.h"
#include "../rwerror.h"
#include "../rwplg.h"
#include "../rwrender.h"
#include "../rwpipeline.h"
#include "../rwobjects.h"
#include "../rwengine.h"
#include "../rwanim.h"
#include "../rwplugins.h"
#include "rwvk.h"
#include "rwvkimpl.h"
#include "MeshOptimize.h"
#include "FoliageImpostor.h"
#include "MegaArenaAllocator.h"
#include "vkbindless_slots.h"
#include "vkmem.h"
#include "vkshadow.h"

#define PLUGIN_ID ID_DRIVER

#ifdef RW_VULKAN

#include "VulkanPlatform.h"

namespace rw {
namespace vulkan {

static bool32 vehicleAlphaPass;
static bool32 hideVehicleWindows;

bool32 setHideVehicleWindows(bool32 enabled)
{
	const bool32 previous = hideVehicleWindows;
	hideVehicleWindows = enabled;
	return previous;
}

bool32 getHideVehicleWindows() { return hideVehicleWindows; }
static bool32 dynamicObjectPass;
static NeoRim::Selection gPedestrianRim;
bool32 setPedestrianRimPass(bool32 enabled) { return gPedestrianRim.SetPedestrian(enabled != 0); }
static AtomicSubmissionStats gAtomicSubmissionStats;
static WorldBackface::Stats gWorldBackfaceStats;
static bool32 gOpaqueOrderEnabled;
static Atomic::RenderCB gOpaqueOrderDefaultWrapper;
static OpaqueOrder::Stats gOpaqueOrderStats;
static UniformAlphaPolicy::BoundStats gAlphaBoundStats;
static StaticReuseAudit::Recording<> gStaticReuse;
void resetStaticReuseSample(bool32 sampled,uint64 sourceFrame){gStaticReuse.Reset(sampled!=0,sourceFrame);}
void staticReuseBoundary(void){gStaticReuse.Boundary();}
void finishStaticReuseDraw(void){gStaticReuse.FinishDraw();}
StaticReuseAudit::Stats getStaticReuseStats(void){return gStaticReuse.stats;}
static bool32 gOpaqueMeshBatchEnabled;
static OpaqueMeshBatch::Stats gOpaqueMeshBatchStats;
void setOpaqueMeshBatchEnabled(bool32 enabled){gOpaqueMeshBatchEnabled=enabled!=0;}
bool32 getOpaqueMeshBatchEnabled(void){return gOpaqueMeshBatchEnabled;}
OpaqueMeshBatch::Stats getOpaqueMeshBatchStats(void){return gOpaqueMeshBatchStats;}
static bool32 gMaskedAlphaPassSkipEnabled;
void setMaskedAlphaPassSkipEnabled(bool32 enabled){gMaskedAlphaPassSkipEnabled=enabled!=0;}
bool32 getMaskedAlphaPassSkipEnabled(void){return gMaskedAlphaPassSkipEnabled;}
static bool32 gClassicFoliageCutoutEnabled;
void setClassicFoliageCutoutEnabled(bool32 enabled){gClassicFoliageCutoutEnabled=enabled!=0;}
bool32 getClassicFoliageCutoutEnabled(void){return gClassicFoliageCutoutEnabled;}
bool32 isDefaultWorldRenderCallback(Atomic *atomic){return atomic&&OpaqueOrder::IsDefaultCallback(atomic->renderCB,Atomic::defaultRenderCB,gOpaqueOrderDefaultWrapper);}
void setOpaqueOrderDefaultRenderWrapper(Atomic::RenderCB callback){gOpaqueOrderDefaultWrapper=callback;}
void setOpaqueOrderEnabled(bool32 enabled){gOpaqueOrderEnabled=enabled!=0;}
bool32 getOpaqueOrderEnabled(void){return gOpaqueOrderEnabled;}
OpaqueOrder::Stats getOpaqueOrderStats(void){return gOpaqueOrderStats;}
void recordOpaqueOrderSwaps(uint32 swaps){gOpaqueOrderStats.swaps+=swaps;}
static void resetStaticInstanceStats(void);
static uint32 gStaticInstanceFrameSerial = 1;
static uint64 gBindlessFrameSerial = 1;
static uint32 gAutoLodBuildsThisFrame = 0;
static void reclaimBindlessMegaArena(uint64 completedSerial);
static bool flushBindlessWorldDraws(void);
static StaticArrayBatch::Stats gStaticArrayStats;
void resetAtomicSubmissionStats(void){
	++gStaticInstanceFrameSerial;
	if(gStaticInstanceFrameSerial == 0) gStaticInstanceFrameSerial = 1;
	++gBindlessFrameSerial;
	reclaimBindlessMegaArena(gBindlessFrameSerial);
	resetStaticInstanceStats();gStaticArrayStats={};gAtomicSubmissionStats={};gOpaqueOrderStats={};gAlphaBoundStats={};gOpaqueMeshBatchStats={};gWorldBackfaceStats={};resetWorldOcclusion();resetStaticReuseSample(0,0);gAutoLodBuildsThisFrame=0;
}
AtomicSubmissionStats getAtomicSubmissionStats(void){return gAtomicSubmissionStats;}
UniformAlphaPolicy::BoundStats getAlphaBoundStats(void){return gAlphaBoundStats;}

static bool32 gWorldBackfaceEnabled;

void setWorldBackfaceEnabled(bool32 enabled){
    if(gWorldBackfaceEnabled!=(enabled!=0)){flushStaticInstances();gWorldBackfaceEnabled=enabled!=0;}
}
bool32 getWorldBackfaceEnabled(void){return gWorldBackfaceEnabled;}
WorldBackface::Stats getWorldBackfaceStats(void){return gWorldBackfaceStats;}
static bool32 gStaticInstancesEnabled;
static bool32 gStaticSubmissionCacheEnabled;
static bool32 gStaticMeshCullEnabled;
static bool32 gStaticArrayBatchEnabled;
static bool32 gCrossArrayBatchEnabled;
// Default-enabled on desktop non-Adreno GPUs; default-disabled on Android and
// Qualcomm Adreno GPUs where fragment nonuniformEXT indexing triggers +3.15 ms
// wavefront waterfalling compared to wave-uniform sampler2DArray.
// -1 = auto by GPU policy, 0 = forced off, 1 = forced on.
static int gBindlessWorldOverride = -1;
static bool32 gAutoLodEnabled = 1;
constexpr uint32 kAutoLodMaxBuildsPerFrame = 2;
static void ensureAutoLodIndices(InstanceDataHeader *header);
static void ensureFoliageDistanceIndices(InstanceDataHeader *header);
static bool isNamedLodModel(const char *name);
static bool flushPendingCrossArray();
static StaticInstances::Stats gStaticInstanceStats;
static DrawProfile::Context gInstanceOwner,gInstanceParents[DrawProfile::ContextDepth];
static unsigned gInstanceDepth;
struct StaticInstanceDraw {
	VkPipeline pipeline=VK_NULL_HANDLE,instanced=VK_NULL_HANDLE;
	VkDescriptorSet texture=VK_NULL_HANDLE;
	VkBuffer vertices=VK_NULL_HANDLE,indices=VK_NULL_HANDLE;
	VkDeviceSize attribOffset=0;
	uint32 first=0,count=0,flags=0;
	PushConstants push{};
	DrawProfile::Context owner;
	uint64 object=0;
	float position[3]{};
	StaticInstances::Bounds bounds;
	bool opaque=false;
	bool cutout=false;
};
static StaticInstanceDraw gInstanceDraws[StaticInstances::Window];
static unsigned gInstanceCount;
static void resetStaticInstanceStats(void){assert(gInstanceCount==0);gStaticInstanceStats={};}

bool32 getStaticInstancesEnabled(void){return gStaticInstancesEnabled;}
bool32 getStaticSubmissionCacheEnabled(void){return gStaticSubmissionCacheEnabled;}
bool32 getStaticMeshCullEnabled(void){return gStaticMeshCullEnabled;}
bool32 getStaticArrayBatchEnabled(void){return gStaticArrayBatchEnabled;}
bool32 getCrossArrayBatchEnabled(void){return gCrossArrayBatchEnabled;}
void setAutoLodEnabled(bool32 enabled){gAutoLodEnabled=enabled!=0;}
bool32 getAutoLodEnabled(void){return gAutoLodEnabled;}
void setBindlessWorldEnabled(bool32 enabled){
	const int next = enabled ? 1 : 0;
	if(gBindlessWorldOverride == next) return;
	flushStaticInstances();
	gBindlessWorldOverride = next;
}
bool32 getBindlessWorldEnabled(void){
	if(gBindlessWorldOverride >= 0)
		return gBindlessWorldOverride != 0 ? 1 : 0;
#ifdef __ANDROID__
	constexpr bool kIsAndroid = true;
#else
	constexpr bool kIsAndroid = false;
#endif
	return shouldDefaultEnableBindlessWorld(
		gvk.deviceProperties.vendorID,
		static_cast<uint32_t>(gvk.deviceProperties.deviceType),
		kIsAndroid) ? 1 : 0;
}
void setCrossArrayBatchEnabled(bool32 enabled){
	if(gCrossArrayBatchEnabled==(enabled!=0)) return;
	flushStaticInstances();
	gCrossArrayBatchEnabled=enabled!=0;
}
void setStaticArrayBatchEnabled(bool32 enabled){gStaticArrayBatchEnabled=enabled!=0;}
void setStaticMeshCullEnabled(bool32 enabled){gStaticMeshCullEnabled=enabled!=0;}
void setStaticSubmissionCacheEnabled(bool32 enabled){
	if(gStaticSubmissionCacheEnabled==(enabled!=0))return;
	flushStaticInstances();
	gStaticSubmissionCacheEnabled=enabled!=0;
}
void setStaticInstancesEnabled(bool32 enabled){
	if(gStaticInstancesEnabled!=(enabled!=0)){flushStaticInstances();gStaticInstancesEnabled=enabled!=0;}
}
StaticInstances::Stats getStaticInstancesStats(void){return gStaticInstanceStats;}
bool32 beginStaticInstanceEntity(int32 model,int32 entityClass,const char *name,uint32 flags,
                                 bool32 classicFoliage){
	if(!gStaticInstancesEnabled&&!gStaticMeshCullEnabled&&!gStaticArrayBatchEnabled&&
	   !gWorldBackfaceEnabled&&!getWorldOcclusionEnabled()&&!gClassicFoliageCutoutEnabled)return 0;
	if(gInstanceDepth<DrawProfile::ContextDepth)gInstanceParents[gInstanceDepth]=gInstanceOwner;
	gInstanceOwner=gInstanceDepth<DrawProfile::ContextDepth?DrawProfile::Entity(model,entityClass,name,flags):DrawProfile::Context{};
	gInstanceOwner.classicFoliage=gInstanceDepth<DrawProfile::ContextDepth && classicFoliage;
	++gInstanceDepth;return 1;
}
void endStaticInstanceEntity(void){
	if(gInstanceDepth && --gInstanceDepth<DrawProfile::ContextDepth)gInstanceOwner=gInstanceParents[gInstanceDepth];
}
// A flush records a continuous run of commands without calling another renderer.
// Reestablish all bindings on the first draw, including after collector fallback.
struct StaticDrawBindings {
	AtomicSubmission::Cache<VkPipeline,VkDescriptorSet,VkPipelineLayout> state;
	VkBuffer vertices=VK_NULL_HANDLE,indices=VK_NULL_HANDLE;
	VkBuffer transforms=VK_NULL_HANDLE;
	VkDeviceSize transformOffset=0;
	bool enabled;

	StaticDrawBindings(bool cache,bool profile):state(cache,profile),enabled(cache){}
};

static void emitStaticInstanceDraw(const StaticInstanceDraw &d,VkPipeline pipeline,
                                   VkBuffer transforms,VkDeviceSize transformOffset,unsigned instances,
                                   StaticDrawBindings &bindings){
	const VkCommandBuffer cb=gvk.frameCommands;
	const VkDeviceSize zero=0;
	const VkPipelineLayout layout=getPipelineLayout();
	if(bindings.enabled){
		if(bindings.state.PipelineBind(pipeline)){}
		bindCachedPipeline(cb,pipeline);
		bindCachedWorldVertexBuffers(cb,d.vertices,d.attribOffset);
		if(instances>1&&(bindings.transforms!=transforms||bindings.transformOffset!=transformOffset)){
			vkCmdBindVertexBuffers(cb,2,1,&transforms,&transformOffset);
			bindings.transforms=transforms;
			bindings.transformOffset=transformOffset;
		}
		bindCachedIndexBuffer16(cb,d.indices);
		if(bindings.state.TextureBind(layout,d.texture)){}
		bindCachedTextureSet(cb,layout,d.texture);
	}else{
		if(bindings.state.PipelineBind(pipeline))
			vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
		const VkBuffer vbos[2]={d.vertices,d.vertices};
		const VkDeviceSize offs[2]={zero,d.attribOffset};
		vkCmdBindVertexBuffers(cb,0,2,vbos,offs);
		bindings.vertices=d.vertices;
		if(instances>1){
			vkCmdBindVertexBuffers(cb,2,1,&transforms,&transformOffset);
			bindings.transforms=transforms;
			bindings.transformOffset=transformOffset;
		}
		vkCmdBindIndexBuffer(cb,d.indices,0,VK_INDEX_TYPE_UINT16);
		bindings.indices=d.indices;
		if(bindings.state.TextureBind(layout,d.texture))
			vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,1,1,&d.texture,0,nil);
	}
	vkCmdPushConstants(cb,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(d.push),&d.push);
	const bool sampled=gpuProfileSampling();
	DrawProfile::Context previousOwner;
	if(sampled){previousOwner=gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity;
		gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity=d.owner;}
	countGpuProfileDraw(d.count*instances,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,d.flags);
	if(sampled)gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity=previousOwner;
	vkCmdDrawIndexed(cb,d.count,instances,d.first,0,0);
	gStaticInstanceStats.emittedIndices+=uint64(d.count)*instances;
}
void flushStaticInstances(void){
	flushImmediateBatch();
	flushBindlessWorldDraws();
	flushPendingCrossArray();
	if(!gInstanceCount)return;
	assert(gvk.inFrame);
	const bool measure=gvk.frameTimestampEnabled!=0;
	const auto start=measure?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
	StaticDrawBindings bindings(gStaticSubmissionCacheEnabled,
		gStaticSubmissionCacheEnabled&&measure);
	if(gInstanceCount==1){
		emitStaticInstanceDraw(gInstanceDraws[0],gInstanceDraws[0].pipeline,VK_NULL_HANDLE,0,1,bindings);
	}else{
		unsigned nextCandidate[StaticInstances::Window];
		bool anyDuplicate=!gStaticSubmissionCacheEnabled;
		if(gStaticSubmissionCacheEnabled){
			// Group potential matches by geometry and texture in submission order.
			// Hash collisions still go through the full state and stereo proofs.
			constexpr unsigned BucketCount=StaticInstances::Window*2;
			unsigned head[BucketCount];
			for(auto &entry:head)entry=gInstanceCount;
			for(unsigned i=gInstanceCount;i>0;){
				--i;
				const auto &draw=gInstanceDraws[i];
				if((!draw.opaque && !draw.cutout) || !draw.instanced){
					nextCandidate[i]=gInstanceCount;
					continue;
				}
				const size_t key=(std::hash<VkBuffer>{}(draw.indices)>>4) ^
					(std::hash<VkDescriptorSet>{}(draw.texture)>>3) ^ (size_t(draw.first)*31);
				const unsigned bucket=unsigned(key%BucketCount);
				const unsigned prev=head[bucket];
				if(prev!=gInstanceCount)anyDuplicate=true;
				nextCandidate[i]=prev;
				head[bucket]=i;
			}
		}
		if(!anyDuplicate){
			for(unsigned i=0;i<gInstanceCount;++i)
				emitStaticInstanceDraw(gInstanceDraws[i],gInstanceDraws[i].pipeline,VK_NULL_HANDLE,0,1,bindings);
		}else{
			bool used[StaticInstances::Window]={};
			for(unsigned i=0;i<gInstanceCount;++i){
				if(used[i])continue;
				unsigned selected[StaticInstances::MaxInstances];
				const auto match=[](const StaticInstanceDraw &a,const StaticInstanceDraw &b){
					return a.object!=b.object && a.opaque==b.opaque && a.cutout==b.cutout &&
						a.pipeline==b.pipeline && a.instanced && a.instanced==b.instanced &&
						a.vertices==b.vertices && a.indices==b.indices && a.first==b.first && a.count==b.count &&
						a.texture==b.texture && a.flags==b.flags && a.owner.model==b.owner.model &&
						a.owner.flags==b.owner.flags &&
						memcmp(a.push.materialColour,b.push.materialColour,64)==0;
				};
				unsigned n=StaticInstances::Plan(gInstanceDraws,gInstanceCount,i,used,selected,match,
					gStaticInstanceStats,gStaticSubmissionCacheEnabled?nextCandidate:nullptr);
				VkBuffer buffer=VK_NULL_HANDLE;VkDeviceSize offset=0;void *mapped=nil;
				if(n>1 && (gInstanceDraws[i].count>~0u/n || !allocateStaticInstanceTransforms(n,&buffer,&offset,&mapped))){
					++gStaticInstanceStats.allocationFailure;n=1;
				}
				if(n>1){
					for(unsigned j=0;j<n;++j){
						float *model=(float*)mapped+j*16;
						memcpy(model,gInstanceDraws[selected[j]].push.model,64);
						// RwModelMatrix restores the root-motion transport row likewise.
						model[3]=model[7]=model[11]=0;model[15]=1;
					}
					++gStaticInstanceStats.groups;gStaticInstanceStats.instances+=n;
					gStaticInstanceStats.savedDraws+=n-1;
				}
				emitStaticInstanceDraw(gInstanceDraws[i],n>1?gInstanceDraws[i].instanced:gInstanceDraws[i].pipeline,buffer,offset,n,bindings);
				for(unsigned j=0;j<n;++j)used[selected[j]]=true;
			}
		}
	}
	gInstanceCount=0;
	if(!bindings.enabled)invalidateCommandBindCache();
	if(gStaticSubmissionCacheEnabled&&measure)
		gAtomicSubmissionStats.Add(bindings.state.stats);
	if(measure)
		gStaticInstanceStats.flushMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
}

struct AtomicMotionRecord
{
	float32 model[16];
	float32 motion[4];
	uint64 serial;
	bool32 initialized;
};

static std::unordered_map<Atomic*, AtomicMotionRecord> atomicMotionHistory;

void
resetAtomicMotionHistory(void)
{
	atomicMotionHistory.clear();
}

static void
packAtomicRootMotion(Atomic *atomic, bool32 potentiallyDynamic,
                     PushConstants &push)
{
	// Affine matrices always have (0,0,0,1) in this row. The shaders restore
	// those constants before use, so the four slots are safe debug-only
	// transport for previous-current root translation and validity.
	float32 motion[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if(gvk.sgsrMode != SGSR_OFF && potentiallyDynamic){
		AtomicMotionRecord &record = atomicMotionHistory[atomic];
		if(record.serial == gvk.motionFrameSerial){
			memcpy(motion, record.motion, sizeof(motion));
		}else{
			if(record.initialized && record.serial+1 == gvk.motionFrameSerial){
				const SceneData *scene = getSceneData();
				for(int32 eye = 0; eye < 2; eye++){
					// SGSR2 receives projection jitter separately. Root velocity is
					// therefore measured between unjittered frames, matching the
					// reference dynamic-motion contract.
					const float32 *currentVp =
						gvk.stereoViewProjectionUnjittered[eye];
					const float32 *previousVp = scene->previousViewProj[eye];
					const float32 *currentModel = push.model;
					const float32 *previousModel = record.model;
					float32 currentClip[4], previousClip[4];
					for(int32 row = 0; row < 4; row++){
						currentClip[row] =
							currentVp[row]*currentModel[12] +
							currentVp[4+row]*currentModel[13] +
							currentVp[8+row]*currentModel[14] +
							currentVp[12+row];
						previousClip[row] =
							previousVp[row]*previousModel[12] +
							previousVp[4+row]*previousModel[13] +
							previousVp[8+row]*previousModel[14] +
							previousVp[12+row];
					}
					if(isfinite(currentClip[3]) && isfinite(previousClip[3]) &&
					   fabsf(currentClip[3]) > 1.0e-6f &&
					   fabsf(previousClip[3]) > 1.0e-6f){
						const float32 x = currentClip[0]/currentClip[3] -
						                  previousClip[0]/previousClip[3];
						const float32 y = currentClip[1]/currentClip[3] -
						                  previousClip[1]/previousClip[3];
						if(isfinite(x) && isfinite(y) && x*x+y*y <= 4.0f){
							motion[eye*2+0] = x;
							motion[eye*2+1] = y;
						}
					}
				}
			}
			memcpy(record.model, push.model, sizeof(record.model));
			memcpy(record.motion, motion, sizeof(record.motion));
			record.serial = gvk.motionFrameSerial;
			record.initialized = 1;
		}
	}
	push.model[3] = motion[0];
	push.model[7] = motion[1];
	push.model[11] = motion[2];
	push.model[15] = motion[3];
}

void
setVehicleAlphaPass(bool32 enabled)
{
	vehicleAlphaPass = enabled;
}

void
setDynamicObjectPass(bool32 enabled)
{
	dynamicObjectPass = enabled;
}

void
destroyStaticBuffer(VkBuffer &buffer, VkDeviceMemory &memory)
{
	if(buffer != VK_NULL_HANDLE)
		removeSunShadowCasterBuffer(buffer);
	if(buffer != VK_NULL_HANDLE || memory != VK_NULL_HANDLE)
		retireBuffer(buffer, memory);
	buffer = VK_NULL_HANDLE;
	memory = VK_NULL_HANDLE;
}

static bool32 copyStaticBufferRange(VkBuffer staging,VkBuffer destination,VkDeviceSize sourceOffset,
                                    VkDeviceSize destinationOffset,VkDeviceSize size)
{
	const VkCommandBuffer command=beginOneShot();
	if(!command) return 0;
	const VkBufferCopy copy={sourceOffset,destinationOffset,size};
	vkCmdCopyBuffer(command,staging,destination,1,&copy);
	VkBufferMemoryBarrier ready={VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
	ready.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
	ready.dstAccessMask=VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT|VK_ACCESS_INDEX_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT;
	ready.srcQueueFamilyIndex=ready.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
	ready.buffer=destination;
	ready.offset=destinationOffset;
	ready.size=size;
	vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     VK_PIPELINE_STAGE_VERTEX_INPUT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     0,0,nil,1,&ready,0,nil);
	return endOneShot(command);
}

// Uploads through a temporary staging buffer into device-local memory. World
// geometry is written once and drawn for the lifetime of the model, so the
// staging cost is paid back immediately by keeping the vertex fetch on fast
// memory.
bool32
uploadStaticBuffer(const void *data, VkDeviceSize size, VkBufferUsageFlags usage,
                   VkBuffer *bufferOut, VkDeviceMemory *memoryOut)
{
	if(!createBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, bufferOut, memoryOut))
		return 0;

	VkBuffer staging = VK_NULL_HANDLE;
	VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
	VkDeviceSize stagingOffset = 0;
	void *mapped = nil;
	if(gvk.inFrame && allocateFrameStaging(size, 16, &staging, &stagingOffset, &mapped)){
		memcpy(mapped, data, (size_t)size);
		const bool32 uploaded = copyStaticBufferRange(staging, *bufferOut, stagingOffset, 0, size);
		if(!uploaded) destroyStaticBuffer(*bufferOut, *memoryOut);
		return uploaded;
	}

	if(!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
	                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &staging, &stagingMemory)){
		destroyStaticBuffer(*bufferOut, *memoryOut);
		return 0;
	}

	if(vkMapMemory(gvk.device, stagingMemory, 0, size, 0, &mapped)!=VK_SUCCESS){
		retireBuffer(staging,stagingMemory);
		destroyStaticBuffer(*bufferOut,*memoryOut);
		return 0;
	}
	memcpy(mapped, data, (size_t)size);
	vkUnmapMemory(gvk.device, stagingMemory);

	const bool32 uploaded=copyStaticBufferRange(staging,*bufferOut,0,0,size);

	// A streamed model may be drawn later in this same frame. Submission order
	// makes the copy visible first; defer the upload source until the frame
	// fence proves that both operations have completed.
	retireBuffer(staging, stagingMemory);
	if(!uploaded) destroyStaticBuffer(*bufferOut,*memoryOut);
	return uploaded;
}

namespace {

constexpr unsigned MaxArrayMeshes=32;
constexpr uint32 MaxArrayIndices=12288;
constexpr size_t ArrayGeometryLimit=16*1024*1024;
constexpr size_t ArrayGeometryUploadLimit=512*1024;
constexpr uint32 CrossGeometryLimit=StaticArrayBatch::CrossGeometryCapacity;
constexpr size_t CrossGeometryUploadLimit=512*1024;
constexpr size_t CrossGeometryEntryLimit=512;
constexpr unsigned CrossGeometryBuildLimit=4;

struct ArrayMaterial {
	float colour[4];
	float surface[2];
	uint32 layer;
};

struct ArrayGeometry {
	VkBuffer buffer=VK_NULL_HANDLE;
	VkDeviceMemory memory=VK_NULL_HANDLE;
	VkDeviceSize indexOffset=0;
	size_t bytes=0;
	uint64 generation=0;
	uint32 first=0;
	bool dual=false;
	std::vector<ArrayMaterial> materials;
	std::vector<uint8> payload;
};

static std::unordered_map<InstanceDataHeader*,std::vector<ArrayGeometry>> arrayGeometry;
static size_t arrayGeometryBytes=0,arrayGeometryUploadBytes=0;
static unsigned arrayGeometryBuildAttempts=0;
static uint64 nextArrayGeometryGeneration=0;

struct CrossGeometry {
	uint32 firstBlock=0;
	VkDeviceSize indexOffset=0;
	uint32 bytes=0;
	uint64 lastUsedFrame=0;
};

struct CrossGeometryHash {
	size_t operator()(const StaticArrayBatch::CrossGeometryKey &key) const noexcept
	{
		size_t hash=0;
		for(auto generation:key)
			hash^=std::hash<uint64>{}(generation)+0x9e3779b9u+(hash<<6)+(hash>>2);
		return hash;
	}
};

static std::unordered_map<StaticArrayBatch::CrossGeometryKey,CrossGeometry,CrossGeometryHash> crossGeometry;
using CrossArena=StaticArrayBatch::CrossGeometryArena<NUM_FRAME_CONTEXTS>;
static CrossArena crossArena;
static VkBuffer crossGeometryBuffer=VK_NULL_HANDLE;
static VkDeviceMemory crossGeometryMemory=VK_NULL_HANDLE;
static bool crossGeometryAllocationAttempted=false;
struct CrossGeometryStaging {
	VkBuffer buffer=VK_NULL_HANDLE;
	VkDeviceMemory memory=VK_NULL_HANDLE;
	uint8 *mapped=nil;
	VkDeviceSize offset=0;
	bool attempted=false;
};
static CrossGeometryStaging crossGeometryStaging[NUM_FRAME_CONTEXTS];
static size_t crossGeometryBytes=0,crossGeometryAttemptedBytes=0;
static uint32 crossGeometryActiveBlocks=0;
static unsigned crossGeometryBuildAttempts=0;
static uint64 crossGeometryFrame=0;

static void retireCrossGeometry(CrossGeometry &batch)
{
	const uint32 blocks=CrossArena::Blocks(batch.bytes);
	if(gvk.inFrame || gvk.hasSubmittedFrame)
		crossArena.Retire(gvk.inFrame?gvk.activeFrame:gvk.lastSubmittedFrame,batch.firstBlock,blocks);
	else
		crossArena.Release(batch.firstBlock,blocks);
	crossGeometryActiveBlocks-=blocks;
	crossGeometryBytes-=batch.bytes;
}

static void retireArrayGeometry(ArrayGeometry &batch)
{
	if(!batch.generation) return;
	// Retiring the source drains draws that may still reference its CPU payload.
	destroyStaticBuffer(batch.buffer,batch.memory);
	for(auto entry=crossGeometry.begin();entry!=crossGeometry.end();){
		if(!StaticArrayBatch::UsesCrossGeometry(entry->first,batch.generation)){
			++entry;
			continue;
		}
		retireCrossGeometry(entry->second);
		entry=crossGeometry.erase(entry);
	}
}

// ---------------------------------------------------------------------------
// Bindless Multi-Draw Indirect static world mega-arena
// ---------------------------------------------------------------------------
constexpr uint32 kBindlessMegaMaxVerts = 360000;
constexpr uint32 kBindlessMegaMaxIndices = 1500000;

struct BindlessMegaGeom {
	uint32 firstVertex = 0;
	uint32 vertexCount = 0;
	uint32 firstIndex = 0;
	uint32 indexCount = 0;
};

struct QueuedBindlessDraw {
	BindlessDrawData data;
	VkDrawIndexedIndirectCommand cmd;
	uint32 profileFlags;
	DrawProfile::Context owner;
};

static VkBuffer gMegaPosBuffer = VK_NULL_HANDLE;
static VkDeviceMemory gMegaPosMemory = VK_NULL_HANDLE;
static VkBuffer gMegaAttribBuffer = VK_NULL_HANDLE;
static VkDeviceMemory gMegaAttribMemory = VK_NULL_HANDLE;
static VkBuffer gMegaIndexBuffer = VK_NULL_HANDLE;
static VkDeviceMemory gMegaIndexMemory = VK_NULL_HANDLE;
static bool gMegaArenaAttempted = false;
static bool gMegaArenaReady = false;
static MegaArenaAllocator gMegaVertAlloc;
static MegaArenaAllocator gMegaIndexAlloc;
static std::unordered_map<InstanceDataHeader *, BindlessMegaGeom> gMegaGeomMap;
static std::vector<QueuedBindlessDraw> gBindlessQueue[2]; // [0]=CULLNONE, [1]=CULLBACK
static bool gBindlessDraining = false;

static void reclaimBindlessMegaArenaImpl(uint64 completedSerial)
{
	gMegaVertAlloc.reclaim(completedSerial);
	gMegaIndexAlloc.reclaim(completedSerial);
}

static bool ensureBindlessMegaArena(void)
{
	if(gMegaArenaReady) return true;
	if(gMegaArenaAttempted || !isBindlessWorldReady()) return false;
	gMegaArenaAttempted = true;
	const VkDeviceSize posBytes = VkDeviceSize(kBindlessMegaMaxVerts) * sizeof(WorldPos);
	const VkDeviceSize attribBytes = VkDeviceSize(kBindlessMegaMaxVerts) * sizeof(WorldAttrib);
	const VkDeviceSize indexBytes = VkDeviceSize(kBindlessMegaMaxIndices) * sizeof(uint16);
	if(!createBuffer(posBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &gMegaPosBuffer, &gMegaPosMemory) ||
	   !createBuffer(attribBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &gMegaAttribBuffer, &gMegaAttribMemory) ||
	   !createBuffer(indexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &gMegaIndexBuffer, &gMegaIndexMemory)){
		if(gMegaPosBuffer) vkDestroyBuffer(gvk.device, gMegaPosBuffer, nil);
		if(gMegaPosMemory) vkFreeMemory(gvk.device, gMegaPosMemory, nil);
		if(gMegaAttribBuffer) vkDestroyBuffer(gvk.device, gMegaAttribBuffer, nil);
		if(gMegaAttribMemory) vkFreeMemory(gvk.device, gMegaAttribMemory, nil);
		if(gMegaIndexBuffer) vkDestroyBuffer(gvk.device, gMegaIndexBuffer, nil);
		if(gMegaIndexMemory) vkFreeMemory(gvk.device, gMegaIndexMemory, nil);
		gMegaPosBuffer = gMegaAttribBuffer = gMegaIndexBuffer = VK_NULL_HANDLE;
		gMegaPosMemory = gMegaAttribMemory = gMegaIndexMemory = VK_NULL_HANDLE;
		return false;
	}
	gMegaVertAlloc.reset(kBindlessMegaMaxVerts);
	gMegaIndexAlloc.reset(kBindlessMegaMaxIndices);
	gMegaArenaReady = true;
	return true;
}

static const BindlessMegaGeom *ensureBindlessMegaGeometry(InstanceDataHeader *header)
{
	if(!header || !header->totalNumVertex || !header->totalNumIndex ||
	   header->vbo == VK_NULL_HANDLE || header->ibo == VK_NULL_HANDLE ||
	   header->vboAttribOffset == 0)
		return nil;
	auto found = gMegaGeomMap.find(header);
	if(found != gMegaGeomMap.end())
		return &found->second;
	if(!ensureBindlessMegaArena())
		return nil;
	uint32 firstVertex = 0, firstIndex = 0;
	if(!gMegaVertAlloc.allocate(header->totalNumVertex, firstVertex))
		return nil;
	if(!gMegaIndexAlloc.allocate(header->totalNumIndex, firstIndex)){
		gMegaVertAlloc.releaseImmediate(firstVertex, header->totalNumVertex);
		return nil;
	}
	const VkCommandBuffer cmd = beginOneShot();
	if(!cmd){
		gMegaVertAlloc.releaseImmediate(firstVertex, header->totalNumVertex);
		gMegaIndexAlloc.releaseImmediate(firstIndex, header->totalNumIndex);
		return nil;
	}
	const VkDeviceSize posSize = VkDeviceSize(header->totalNumVertex) * sizeof(WorldPos);
	const VkDeviceSize attribSize = VkDeviceSize(header->totalNumVertex) * sizeof(WorldAttrib);
	const VkDeviceSize idxSize = VkDeviceSize(header->totalNumIndex) * sizeof(uint16);
	const VkBufferCopy posCopy = { 0, VkDeviceSize(firstVertex) * sizeof(WorldPos), posSize };
	const VkBufferCopy attribCopy = { header->vboAttribOffset, VkDeviceSize(firstVertex) * sizeof(WorldAttrib), attribSize };
	const VkBufferCopy idxCopy = { 0, VkDeviceSize(firstIndex) * sizeof(uint16), idxSize };
	vkCmdCopyBuffer(cmd, header->vbo, gMegaPosBuffer, 1, &posCopy);
	vkCmdCopyBuffer(cmd, header->vbo, gMegaAttribBuffer, 1, &attribCopy);
	vkCmdCopyBuffer(cmd, header->ibo, gMegaIndexBuffer, 1, &idxCopy);

	VkBufferMemoryBarrier barriers[3] = {};
	for(int b = 0; b < 3; ++b){
		barriers[b].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
		barriers[b].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barriers[b].dstAccessMask = b < 2 ? VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT : VK_ACCESS_INDEX_READ_BIT;
		barriers[b].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barriers[b].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	}
	barriers[0].buffer = gMegaPosBuffer;    barriers[0].offset = posCopy.dstOffset;    barriers[0].size = posSize;
	barriers[1].buffer = gMegaAttribBuffer; barriers[1].offset = attribCopy.dstOffset; barriers[1].size = attribSize;
	barriers[2].buffer = gMegaIndexBuffer;  barriers[2].offset = idxCopy.dstOffset;    barriers[2].size = idxSize;
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
	                     0, 0, nil, 3, barriers, 0, nil);
	if(!endOneShot(cmd)){
		gMegaVertAlloc.releaseImmediate(firstVertex, header->totalNumVertex);
		gMegaIndexAlloc.releaseImmediate(firstIndex, header->totalNumIndex);
		return nil;
	}
	BindlessMegaGeom geom = { firstVertex, header->totalNumVertex, firstIndex, header->totalNumIndex };
	auto inserted = gMegaGeomMap.emplace(header, geom);
	return &inserted.first->second;
}

static void forgetBindlessMegaGeometry(InstanceDataHeader *header)
{
	auto found = gMegaGeomMap.find(header);
	if(found == gMegaGeomMap.end()) return;
	// Defer span recycling until every in-flight frame slot has retired.
	const uint64 readyFrame = gBindlessFrameSerial + NUM_FRAME_CONTEXTS + 1;
	gMegaVertAlloc.retire(found->second.firstVertex, found->second.vertexCount, readyFrame);
	gMegaIndexAlloc.retire(found->second.firstIndex, found->second.indexCount, readyFrame);
	gMegaGeomMap.erase(found);
}

static void clearBindlessMegaArena(void)
{
	gBindlessQueue[0].clear();
	gBindlessQueue[1].clear();
	gMegaGeomMap.clear();
	if(gMegaPosBuffer){
		vkDestroyBuffer(gvk.device, gMegaPosBuffer, nil);
		releaseBufferMemory(gMegaPosBuffer);
	}
	if(gMegaPosMemory) vkFreeMemory(gvk.device, gMegaPosMemory, nil);
	if(gMegaAttribBuffer){
		vkDestroyBuffer(gvk.device, gMegaAttribBuffer, nil);
		releaseBufferMemory(gMegaAttribBuffer);
	}
	if(gMegaAttribMemory) vkFreeMemory(gvk.device, gMegaAttribMemory, nil);
	if(gMegaIndexBuffer){
		vkDestroyBuffer(gvk.device, gMegaIndexBuffer, nil);
		releaseBufferMemory(gMegaIndexBuffer);
	}
	if(gMegaIndexMemory) vkFreeMemory(gvk.device, gMegaIndexMemory, nil);
	gMegaPosBuffer = gMegaAttribBuffer = gMegaIndexBuffer = VK_NULL_HANDLE;
	gMegaPosMemory = gMegaAttribMemory = gMegaIndexMemory = VK_NULL_HANDLE;
	gMegaArenaReady = false;
	gMegaArenaAttempted = false;
	gMegaVertAlloc.reset(0);
	gMegaIndexAlloc.reset(0);
}

static bool flushBindlessWorldDrawsImpl(void)
{
	const size_t total = gBindlessQueue[0].size() + gBindlessQueue[1].size();
	if(total == 0 || gBindlessDraining)
		return false;
	gBindlessDraining = true;
	const VkCommandBuffer cmd = gvk.frameCommands;
	const VkPipelineLayout blLayout = getBindlessPipelineLayout();
	const VkDescriptorSet sets[3] = {
		getSceneDescriptor(),
		getBindlessTextureSet(),
		getBindlessDrawDescriptor()
	};
	const VkBuffer vbos[2] = { gMegaPosBuffer, gMegaAttribBuffer };
	const VkDeviceSize vboOffsets[2] = { 0, 0 };
	const bool canMdi = gvk.deviceFeatures.multiDrawIndirect &&
	                    gvk.deviceFeatures.drawIndirectFirstInstance;
	bool boundShared = false;

	// Emit CULLBACK (bucket 1) first for tighter front-to-back LRZ, then CULLNONE (bucket 0).
	for(int pass = 0; pass < 2; ++pass){
		const int bucket = pass == 0 ? 1 : 0;
		auto &queue = gBindlessQueue[bucket];
		if(queue.empty()) continue;
		const VkPipeline pipe = getBindlessWorldPipeline(bucket == 1);
		if(pipe == VK_NULL_HANDLE){
			queue.clear();
			continue;
		}
		BindlessDrawData *drawsDst = nil;
		VkDrawIndexedIndirectCommand *cmdsDst = nil;
		VkBuffer indBuf = VK_NULL_HANDLE;
		VkDeviceSize indOff = 0;
		uint32 firstInstance = 0;
		const uint32 count = (uint32)queue.size();
		if(!allocateBindlessDrawBatch(count, &drawsDst, &cmdsDst, &indBuf, &indOff, &firstInstance)){
			queue.clear();
			continue;
		}
		if(!boundShared){
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blLayout, 0, 3, sets, 0, nil);
			vkCmdBindVertexBuffers(cmd, 0, 2, vbos, vboOffsets);
			vkCmdBindIndexBuffer(cmd, gMegaIndexBuffer, 0, VK_INDEX_TYPE_UINT16);
			boundShared = true;
		}
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
		const bool sampled = gpuProfileSampling();
		DrawProfile::Context prevOwner;
		if(sampled) prevOwner = gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity;
		for(uint32 j = 0; j < count; ++j){
			drawsDst[j] = queue[j].data;
			cmdsDst[j] = queue[j].cmd;
			cmdsDst[j].firstInstance = firstInstance + j;
			if(sampled) gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity = queue[j].owner;
			countGpuProfileDraw(queue[j].cmd.indexCount, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, queue[j].profileFlags);
		}
		if(sampled) gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity = prevOwner;
		if(canMdi){
			const uint32 maxDrawCount = gvk.deviceProperties.limits.maxDrawIndirectCount ?
				gvk.deviceProperties.limits.maxDrawIndirectCount : 1u;
			uint32 issued = 0;
			while(issued < count){
				const uint32 batch = (count - issued) < maxDrawCount ? (count - issued) : maxDrawCount;
				vkCmdDrawIndexedIndirect(cmd, indBuf,
					indOff + VkDeviceSize(issued) * sizeof(VkDrawIndexedIndirectCommand),
					batch, sizeof(VkDrawIndexedIndirectCommand));
				issued += batch;
			}
		}else{
			for(uint32 j = 0; j < count; ++j){
				const auto &c = cmdsDst[j];
				vkCmdDrawIndexed(cmd, c.indexCount, 1, c.firstIndex, c.vertexOffset, c.firstInstance);
			}
		}
		queue.clear();
	}

	if(boundShared){
		// Restore Set 0 (and Set 3 when world effects are active) on the
		// regular pipeline layout and invalidate bind cache so subsequent
		// non-bindless draws cleanly rebind their own state.
		const VkDescriptorSet sceneSet = getSceneDescriptor();
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, getPipelineLayout(),
		                        0, 1, &sceneSet, 0, nil);
		rebindEnvironmentDescriptor(cmd);
		invalidateCommandBindCache();
	}
	gBindlessDraining = false;
	return boundShared;
}

static void forgetStaticArrayGeometry(InstanceDataHeader *header)
{
	forgetBindlessMegaGeometry(header);
	if(!header->arrayBatches) return;
	header->arrayBatches=nil;
	auto found=arrayGeometry.find(header);
	if(found==arrayGeometry.end()) return;
	for(auto &batch:found->second){
		retireArrayGeometry(batch);
		arrayGeometryBytes-=batch.bytes;
	}
	arrayGeometry.erase(found);
}

static void fillArrayMaterial(const Geometry *geometry,const Material &material,ArrayMaterial &out)
{
	const bool modulate=(geometry->flags & Geometry::MODULATE)!=0;
	out.colour[0]=modulate?material.color.red/255.0f:1.0f;
	out.colour[1]=modulate?material.color.green/255.0f:1.0f;
	out.colour[2]=modulate?material.color.blue/255.0f:1.0f;
	out.colour[3]=1.0f;
	out.surface[0]=material.surfaceProps.ambient;
	out.surface[1]=material.surfaceProps.diffuse;
}

static bool arrayMeshTexture(const InstanceData &mesh,StaticArrayTexture &out)
{
	const Material *material=mesh.material;
	if(!mesh.numIndex || mesh.numIndex%3 || mesh.vertexAlpha ||
	   !material || material->color.alpha!=255 || !material->texture ||
	   MatFX::get(material) || !isfinite(material->surfaceProps.ambient) ||
	   !isfinite(material->surfaceProps.diffuse)) return false;
	auto *texture=material->texture;
	if(gvk.neoEnabled && findNeoGlossRaster(texture) != nil) return false;
	return getStaticArrayTexture(texture->raster,texture->getFilter(),
	                             texture->getAddressU(),texture->getAddressV(),out);
}

static bool arrayMeshTextureDual(const Geometry *geometry,const InstanceData &mesh,
                                 StaticArrayTexture &out,Raster *&outLightmap)
{
	if(!gvk.neoEnabled || geometry->numTexCoordSets<=1) return false;
	const Material *material=mesh.material;
	if(!mesh.numIndex || mesh.numIndex%3 || mesh.vertexAlpha ||
	   !material || material->color.alpha!=255 || !material->texture ||
	   !isfinite(material->surfaceProps.ambient) ||
	   !isfinite(material->surfaceProps.diffuse)) return false;
	MatFX *fx=MatFX::get(material);
	if(!fx || fx->getEffects(material)!=MatFX::DUAL) return false;
	Texture *dualTex=fx->getDualTexture();
	if(!dualTex || !dualTex->raster) return false;
	auto *texture=material->texture;
	if(findNeoGlossRaster(texture) != nil) return false;
	if(!getStaticArrayTexture(texture->raster,texture->getFilter(),
	                          texture->getAddressU(),texture->getAddressV(),out))
		return false;
	outLightmap=dualTex->raster;
	return true;
}

static bool equalArrayMaterial(const ArrayMaterial &a,const ArrayMaterial &b)
{
	return a.layer==b.layer && memcmp(a.colour,b.colour,sizeof(a.colour))==0 &&
	       memcmp(a.surface,b.surface,sizeof(a.surface))==0;
}

static StaticArrayBatch::Result buildStaticArrayGeometry(InstanceDataHeader *header,uint32 first,
                                     const ArrayMaterial *materials,unsigned count,
                                     uint32 elements,ArrayGeometry &batch,bool keepPayload)
{
	using Result=StaticArrayBatch::Result;
	const size_t maxBytes=size_t(elements)*(sizeof(WorldArrayVertex)+sizeof(uint32));
	if(maxBytes>ArrayGeometryUploadLimit-arrayGeometryUploadBytes || arrayGeometryBuildAttempts>=8)
		return Result::GeometryBuildBudget;
	if(header->totalNumVertex>65536) return Result::GeometryInput;
	if(maxBytes>ArrayGeometryLimit-arrayGeometryBytes+batch.bytes) return Result::GeometryMemoryLimit;
	++arrayGeometryBuildAttempts;

	const auto *src=reinterpret_cast<const WorldVertex *>(header->vertexBuffer);
	std::vector<WorldArrayVertex> vertices;
	std::vector<uint32> indices(elements);
	std::vector<uint32> remap(header->totalNumVertex,UINT32_MAX);
	vertices.reserve(elements);
	uint32 indexOffset=0;
	for(unsigned i=0;i<count;++i){
		const auto &mesh=header->inst[first+i];
		const auto append=[&](uint16 original){
			const uint32 vertexIndex=(uint32)vertices.size();
			const WorldVertex &sv = src[original];
			WorldPos packedPos = {};
			WorldAttrib packedAttrib = {};
			packWorldVertexToStreams(sv.position, sv.normal, sv.colour,
			                         sv.texCoord, sv.texCoord1,
			                         packedPos, packedAttrib);
			WorldArrayVertex vertex = {};
			memcpy(vertex.position, packedPos.position, sizeof(vertex.position));
			memcpy(vertex.normal, packedAttrib.normal, sizeof(vertex.normal));
			memcpy(vertex.colour, packedAttrib.colour, sizeof(vertex.colour));
			memcpy(vertex.texCoord, packedAttrib.texCoord, sizeof(vertex.texCoord));
			for(int c = 0; c < 4; ++c){
				const float v = materials[i].colour[c] < 0.0f ? 0.0f :
					(materials[i].colour[c] > 1.0f ? 1.0f : materials[i].colour[c]);
				vertex.materialColour[c] = (uint8)(v * 255.0f + 0.5f);
			}
			vertex.surface[0] = packHalf(materials[i].surface[0]);
			vertex.surface[1] = packHalf(materials[i].surface[1]);
			vertex.layer = materials[i].layer;
			vertices.push_back(vertex);
			return vertexIndex;
		};
		if(!StaticArrayBatch::RemapRange(header->indexBuffer+mesh.offset/2,mesh.numIndex,
		                               remap.data(),header->totalNumVertex,(uint32)vertices.size(),
		                               indices.data()+indexOffset,append)) return Result::GeometryInput;
		indexOffset+=mesh.numIndex;
	}
	ArrayGeometry replacement;
	replacement.first=first;
	replacement.dual=false;
	replacement.indexOffset=vertices.size()*sizeof(WorldArrayVertex);
	replacement.bytes=size_t(replacement.indexOffset)+indices.size()*sizeof(uint32);
	replacement.materials.assign(materials,materials+count);
	std::vector<uint8> upload(replacement.bytes);
	memcpy(upload.data(),vertices.data(),size_t(replacement.indexOffset));
	memcpy(upload.data()+replacement.indexOffset,indices.data(),indices.size()*sizeof(uint32));
	if(!uploadStaticBuffer(upload.data(),upload.size(),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
	                       &replacement.buffer,&replacement.memory)) return Result::GeometryUpload;
	if(keepPayload) replacement.payload=std::move(upload);
	replacement.generation=++nextArrayGeometryGeneration;
	retireArrayGeometry(batch);
	arrayGeometryBytes+=replacement.bytes;
	arrayGeometryBytes-=batch.bytes;
	arrayGeometryUploadBytes+=replacement.bytes;
	++gStaticArrayStats.cacheBuilds;
	batch=std::move(replacement);
	return Result::Ready;
}

struct CrossArrayDraw {
	VkPipeline pipeline,crossPipeline;
	VkDescriptorSet texture;
	VkBuffer buffer;
	VkDeviceSize indexOffset;
	const uint8 *payload;
	uint64 generation;
	uint32 elements;
	PushConstants push;
	DrawProfile::Context owner;
	const Atomic *atomic;
	bool duplicateSingleton;
	uint32 pageIndex,samplerKey;
	bool adjacentSingleton;
};

static CrossArrayDraw crossArrayDraws[CrossArrayMaxObjects];
static unsigned crossArrayDrawCount=0;
static uint32 crossArrayElements=0;
static bool crossArrayDraining=false;
static bool crossArrayTimingSampling=false;
using CrossBindings=StaticArrayBatch::CrossArrayBindings<VkPipeline,VkDescriptorSet>;
static CrossBindings crossBindings;

static void profileArrayDraw(uint32 elements,const DrawProfile::Context &owner)
{
	if(!gpuProfileSampling()) return;
	auto &context=gvk.frames[gvk.activeFrame].gpuProfile.geometry.entity;
	const auto previous=context;
	context=owner;
	countGpuProfileDraw(elements,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,DrawProfile::Mesh|DrawProfile::WritesDepth);
	context=previous;
}

static void emitArrayDraw(const CrossArrayDraw &draw,bool queued)
{
	const auto command=gvk.frameCommands;
	const auto layout=getPipelineLayout();
	const VkDeviceSize zero=0;
	if(queued){
		// Both array variants use the same layout. A texture bind leaves
		// the cached set 2 transform range valid for the next merged draw.
		const unsigned changes=crossBindings.UpdateDraw(draw.pipeline,draw.texture);
		++gStaticArrayStats.crossOrdinaryDraws;
		gStaticArrayStats.crossOrdinaryPipelineBinds+=bool(changes&CrossBindings::BindPipeline);
		gStaticArrayStats.crossOrdinaryTextureBinds+=bool(changes&CrossBindings::BindTexture);
	}else{
		crossBindings.Invalidate();
	}
	bindCachedPipeline(command,draw.pipeline);
	bindCachedVertexBuffer0(command,draw.buffer,zero);
	vkCmdBindIndexBuffer(command,draw.buffer,draw.indexOffset,VK_INDEX_TYPE_UINT32);
	gvk.bindCacheIbo=VK_NULL_HANDLE;
	bindCachedTextureSet(command,layout,draw.texture);
	vkCmdPushConstants(command,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(draw.push),&draw.push);
	profileArrayDraw(draw.elements,draw.owner);
	vkCmdDrawIndexed(command,draw.elements,1,0,0,0);
}

static bool evictOldestCrossGeometry()
{
	auto oldest=crossGeometry.end();
	for(auto entry=crossGeometry.begin();entry!=crossGeometry.end();++entry){
		if(crossGeometryFrame-entry->second.lastUsedFrame<=1) continue;
		if(oldest==crossGeometry.end() || entry->second.lastUsedFrame<oldest->second.lastUsedFrame)
			oldest=entry;
	}
	if(oldest==crossGeometry.end()) return false;
	retireCrossGeometry(oldest->second);
	crossGeometry.erase(oldest);
	return true;
}

static bool prepareCrossGeometryBuffers(CrossGeometryStaging &staging)
{
	if(!crossGeometryAllocationAttempted){
		crossGeometryAllocationAttempted=true;
		createBuffer(CrossGeometryLimit,
			VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
			VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&crossGeometryBuffer,&crossGeometryMemory);
	}
	if(!crossGeometryBuffer) return false;
	if(!staging.attempted){
		staging.attempted=true;
		void *mapped=nil;
		if(createBuffer(CrossGeometryUploadLimit,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
			VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
			&staging.buffer,&staging.memory) &&
		   vkMapMemory(gvk.device,staging.memory,0,CrossGeometryUploadLimit,0,&mapped)==VK_SUCCESS){
			staging.mapped=static_cast<uint8 *>(mapped);
		}
	}
	return staging.mapped!=nil;
}

static CrossGeometry *buildCrossGeometry(const StaticArrayBatch::CrossGeometryKey &key)
{
	size_t vertexBytes=0;
	for(unsigned i=0;i<crossArrayDrawCount;++i) vertexBytes+=crossArrayDraws[i].indexOffset;
	const size_t indexBytes=size_t(crossArrayElements)*sizeof(uint32);
	const size_t totalBytes=vertexBytes+indexBytes;
	if(!gvk.inFrame || crossGeometryBuildAttempts>=CrossGeometryBuildLimit ||
	   totalBytes>CrossGeometryUploadLimit-crossGeometryAttemptedBytes) return nil;
	++crossGeometryBuildAttempts;
	crossGeometryAttemptedBytes+=totalBytes;
	const uint32 bytes=(uint32)totalBytes;
	auto &staging=crossGeometryStaging[gvk.activeFrame];
	if(!prepareCrossGeometryBuffers(staging)) return nil;

	const uint32 blocks=CrossArena::Blocks(bytes);
	while(crossGeometry.size()>=CrossGeometryEntryLimit ||
	      blocks>CrossArena::BlockCount-crossGeometryActiveBlocks){
		if(!evictOldestCrossGeometry()){
			++gStaticArrayStats.crossArenaMisses;
			return nil;
		}
	}
	const uint32 firstBlock=crossArena.Reserve(blocks);
	if(firstBlock==CrossArena::Invalid){
		++gStaticArrayStats.crossArenaMisses;
		// A later fence frees pending ranges. If the arena is fragmented,
		// retire one cold batch and retry on a subsequent frame.
		if(!crossArena.HasRetired()) evictOldestCrossGeometry();
		return nil;
	}

	auto entry=crossGeometry.end();
	try {
		entry=crossGeometry.try_emplace(key).first;
	} catch(const std::bad_alloc &) {
		crossArena.Release(firstBlock,blocks);
		return nil;
	}
	auto *upload=staging.mapped+staging.offset;
	uint32 vertexBase=0,indexBase=0;
	for(unsigned i=0;i<crossArrayDrawCount;++i){
		const auto &draw=crossArrayDraws[i];
		const uint32 vertexCount=(uint32)(draw.indexOffset/sizeof(WorldArrayVertex));
		for(uint32 vertex=0;vertex<vertexCount;++vertex){
			WorldArrayVertex data;
			memcpy(&data,draw.payload+vertex*sizeof(data),sizeof(data));
			data.layer=StaticArrayBatch::EncodeCrossLayer(data.layer,i);
			memcpy(upload+(vertexBase+vertex)*sizeof(data),&data,sizeof(data));
		}
		StaticArrayBatch::CopyRebasedCrossIndices(upload+vertexBytes+indexBase*sizeof(uint32),
			draw.payload+draw.indexOffset,draw.elements,vertexBase);
		vertexBase+=vertexCount;
		indexBase+=draw.elements;
	}
	const VkDeviceSize vertexOffset=VkDeviceSize(firstBlock)*StaticArrayBatch::CrossGeometryBlockBytes;
	if(!copyStaticBufferRange(staging.buffer,crossGeometryBuffer,staging.offset,vertexOffset,bytes)){
		crossGeometry.erase(entry);
		crossArena.Release(firstBlock,blocks);
		return nil;
	}
	staging.offset+=bytes;
	auto &cached=entry->second;
	cached.firstBlock=firstBlock;
	cached.indexOffset=vertexOffset+vertexBytes;
	cached.bytes=bytes;
	cached.lastUsedFrame=crossGeometryFrame;
	crossGeometryActiveBlocks+=blocks;
	crossGeometryBytes+=bytes;
	gStaticArrayStats.crossCacheUploadBytes+=bytes;
	++gStaticArrayStats.crossCacheBuilds;
	return &cached;
}

struct CrossFlushTiming {
	using Clock=std::chrono::steady_clock;
	bool sampled;
	Clock::time_point cursor;

	void Mark(double &phase,Clock::time_point end){
		phase+=std::chrono::duration<double,std::milli>(end-cursor).count();
		cursor=end;
	}
	void Mark(double &phase){
		if(sampled) Mark(phase,Clock::now());
	}
};

static bool emitCrossArrayBatch(CrossFlushTiming &timing)
{
	bool crossesObjects=false;
	StaticArrayBatch::CrossGeometryKey key={};
	const auto &first=crossArrayDraws[0];
	if(crossArrayDrawCount>1){
		for(unsigned i=0;i<crossArrayDrawCount;++i){
			const auto &draw=crossArrayDraws[i];
			key[i]=draw.generation;
			crossesObjects|=draw.atomic!=first.atomic;
		}
	}
	const CrossGeometry *cached=nil;
	if(crossesObjects){
		const auto entry=crossGeometry.find(key);
		if(entry!=crossGeometry.end()){
			++gStaticArrayStats.crossCacheHits;
			entry->second.lastUsedFrame=crossGeometryFrame;
			cached=&entry->second;
		}else{
			++gStaticArrayStats.crossCacheMisses;
		}
	}
	timing.Mark(gStaticArrayStats.crossLookupMs);
	if(!crossesObjects) return false;
	if(!cached){
		cached=buildCrossGeometry(key);
		timing.Mark(gStaticArrayStats.crossBuildMs);
	}
	CrossArrayStream stream{};
	if(!cached){
		++gStaticArrayStats.crossFallbacks;
		return false;
	}
	if(!allocateCrossArrayStream(crossArrayDrawCount,stream)){
		timing.Mark(gStaticArrayStats.crossTransformMs);
		++gStaticArrayStats.crossFallbacks;
		return false;
	}
	for(unsigned i=0;i<crossArrayDrawCount;++i){
		const auto &draw=crossArrayDraws[i];
		auto *object=stream.mapped+i*sizeof(CrossArrayObject);
		memcpy(object+offsetof(CrossArrayObject,model),draw.push.model,sizeof(draw.push.model));
		memcpy(object+offsetof(CrossArrayObject,ambient),draw.push.ambientLight,sizeof(draw.push.ambientLight));
		memcpy(object+offsetof(CrossArrayObject,directional),draw.push.lightDirColour,sizeof(draw.push.lightDirColour));
		gStaticArrayStats.duplicateMergedLayers+=draw.duplicateSingleton;
		gStaticArrayStats.adjacentMerged+=draw.adjacentSingleton;
	}
	timing.Mark(gStaticArrayStats.crossTransformMs);
	const auto command=gvk.frameCommands;
	const auto layout=getPipelineLayout();
	const VkDeviceSize vertexOffset=VkDeviceSize(cached->firstBlock)*StaticArrayBatch::CrossGeometryBlockBytes;
	const unsigned changes=crossBindings.Update(first.crossPipeline,first.texture,stream.descriptor,stream.pageOffset);
	if(changes&CrossBindings::BindPipeline){
		++gStaticArrayStats.crossPipelineBinds;
	}
	bindCachedPipeline(command,first.crossPipeline);
	bindCachedVertexBuffer0(command,crossGeometryBuffer,vertexOffset);
	vkCmdBindIndexBuffer(command,crossGeometryBuffer,cached->indexOffset,VK_INDEX_TYPE_UINT32);
	gvk.bindCacheIbo=VK_NULL_HANDLE;
	const bool bindTexture=changes&CrossBindings::BindTexture;
	const bool bindTransforms=changes&CrossBindings::BindTransforms;
	const bool needTexture=bindTexture && (gvk.bindCacheTexSet!=first.texture || gvk.bindCacheTexLayout!=layout);
	if(needTexture || bindTransforms){
		const VkDescriptorSet sets[]={first.texture,stream.descriptor};
		vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,
		                       needTexture?1:2,unsigned(needTexture)+unsigned(bindTransforms),
		                       sets+(needTexture?0:1),bindTransforms?1:0,bindTransforms?&stream.pageOffset:nil);
		if(needTexture){
			gvk.bindCacheTexSet=first.texture;
			gvk.bindCacheTexLayout=layout;
		}
	}
	if(bindTexture || bindTransforms){
		++gStaticArrayStats.crossDescriptorBinds;
		if(bindTransforms) ++gStaticArrayStats.crossTransformBinds;
	}
	profileArrayDraw(crossArrayElements,DrawProfile::Context{});
	vkCmdDrawIndexed(command,crossArrayElements,1,0,0,stream.firstObject);
	++gStaticArrayStats.crossBatches;
	gStaticArrayStats.crossSavedDraws+=crossArrayDrawCount-1;
	gStaticArrayStats.crossUploadBytes+=crossArrayDrawCount*sizeof(CrossArrayObject);
	return true;
}

static void flushCrossArrayDraws()
{
	if(!crossArrayDrawCount || crossArrayDraining) return;
	// Upload staging buffers and evicted cache entries use fence-based retirement,
	// which flushes queued draws before retiring a buffer.
	crossArrayDraining=true;
	const bool profile=gvk.frameTimestampEnabled!=0;
	using Clock=CrossFlushTiming::Clock;
	const auto start=profile?Clock::now():Clock::time_point{};
	CrossFlushTiming timing{profile && crossArrayTimingSampling,start};
	const bool merged=crossArrayDrawCount>1 && emitCrossArrayBatch(timing);
	if(!merged)
		for(unsigned i=0;i<crossArrayDrawCount;++i) emitArrayDraw(crossArrayDraws[i],true);
	crossArrayDrawCount=0;
	crossArrayElements=0;
	crossArrayDraining=false;
	if(profile){
		const auto end=Clock::now();
		gStaticArrayStats.crossFlushMs+=std::chrono::duration<double,std::milli>(end-start).count();
		if(timing.sampled)
			timing.Mark(merged?gStaticArrayStats.crossRecordMs:gStaticArrayStats.crossFallbackMs,end);
	}
}

static void submitArrayDraw(const CrossArrayDraw &draw)
{
	if(!draw.crossPipeline || !StaticArrayBatch::FitsCrossBatch(0,0,draw.elements)){
		flushStaticInstances();
		emitArrayDraw(draw,false);
		return;
	}
	if(gInstanceCount) flushStaticInstances();
	if(crossArrayDrawCount){
		const auto &first=crossArrayDraws[0];
		if(first.crossPipeline!=draw.crossPipeline || first.texture!=draw.texture ||
		   !StaticArrayBatch::FitsCrossBatch(crossArrayDrawCount,crossArrayElements,draw.elements))
			flushCrossArrayDraws();
	}
	crossArrayDraws[crossArrayDrawCount++]=draw;
	crossArrayElements+=draw.elements;
}

static unsigned drawStaticArrayBatch(const Atomic *atomic,const Geometry *geometry,InstanceDataHeader *header,
                                     uint32 first,const PushConstants &push,
                                     const StaticMeshVisibility::Frusta *frusta,bool allowCross)
{
	using Result=StaticArrayBatch::Result;
	if((!allowCross && first+1>=header->numMeshes) || !header->vertexBuffer || !header->indexBuffer) return 0;
	const bool skylineSeed = allowCross && first == 0 && header->numMeshes == 1 &&
		isNamedLodModel(gInstanceOwner.name);
	if(first+1>=header->numMeshes && !crossArrayDrawCount && !skylineSeed) return 0;
	StaticArrayTexture textures[MaxArrayMeshes];
	unsigned count=0;
	uint32 elements=0;
	for(;count<MaxArrayMeshes && first+count<header->numMeshes;++count){
		const auto &range=header->inst[first+count];
		if(range.numIndex>MaxArrayIndices-elements || range.offset%2 ||
		   range.offset/2>header->totalNumIndex ||
		   range.numIndex>header->totalNumIndex-range.offset/2 ||
		   (frusta && !frusta->Visible(range.visibilityBounds)) ||
		   !arrayMeshTexture(range,textures[count])) break;
		if(count && (textures[count].width!=textures[0].width ||
		             textures[count].height!=textures[0].height ||
		             textures[count].samplerKey!=textures[0].samplerKey)) break;
		elements+=range.numIndex;
	}
	if(!count || (count<2&&!allowCross)) return 0;
	if(count==1){
		if(crossArrayDrawCount){
			if(!StaticArrayBatch::FitsCrossBatch(crossArrayDrawCount,crossArrayElements,elements))
				return 0;
			const auto &firstQueued=crossArrayDraws[0];
			if(firstQueued.atomic==atomic || firstQueued.samplerKey!=textures[0].samplerKey)
				return 0;
		}else if(!skylineSeed || !StaticArrayBatch::FitsCrossBatch(0,0,elements)){
			return 0;
		}
	}
	const auto alphaFunction=gstate.alphaTestFunction;
	gstate.alphaTestFunction=ALPHAALWAYS;
	const VkPipeline pipeline=getPipeline(SHADER_WORLD_ARRAY,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
	const VkPipeline crossPipeline=allowCross?getPipeline(SHADER_WORLD_ARRAY_CROSS,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST):VK_NULL_HANDLE;
	gstate.alphaTestFunction=alphaFunction;
	if(!pipeline) return gStaticArrayStats.Fallback(Result::PipelineUnavailable);
	if(count==1 && (!crossPipeline || (crossArrayDrawCount && crossArrayDraws[0].crossPipeline!=crossPipeline))) return 0;

	uint32 adjacentPage=StaticArrayBatch::MaxPages;
	if(count==1 && crossArrayDrawCount &&
	   StaticArrayBatch::FitsCrossBatch(crossArrayDrawCount,crossArrayElements,elements)){
		const auto &previous=crossArrayDraws[crossArrayDrawCount-1];
		if(previous.atomic!=atomic && previous.crossPipeline==crossPipeline &&
		   previous.samplerKey==textures[0].samplerKey)
			adjacentPage=previous.pageIndex;
	}
	const bool residentOnlyProbe = (count == 1) && !skylineSeed;
	const auto baseLayer=getStaticArrayLayer(textures[0],StaticArrayBatch::MaxPages,residentOnlyProbe,
	                                        count>1?&textures[1]:nil,adjacentPage);
	if(count==1 && (!baseLayer.page || (crossArrayDrawCount && baseLayer.page!=crossArrayDraws[0].texture))) return 0;
	if(!baseLayer.page) return gStaticArrayStats.Fallback(baseLayer.result);
	ArrayMaterial materials[MaxArrayMeshes];
	elements=0;
	unsigned available=0;
	unsigned duplicates=0;
	auto layerResult=Result::Ready;
	for(;available<count;++available){
		const auto layer=available==0?baseLayer:getStaticArrayLayer(textures[available],baseLayer.pageIndex);
		if(!layer.page){layerResult=layer.result;break;}
		auto &range=header->inst[first+available];
		fillArrayMaterial(geometry,*range.material,materials[available]);
		materials[available].layer=layer.layer;
		duplicates+=layer.duplicate;
		elements+=range.numIndex;
	}
	if(available<2 && count>1) return gStaticArrayStats.Fallback(layerResult);

	auto *batchesPtr=static_cast<std::vector<ArrayGeometry> *>(header->arrayBatches);
	if(!batchesPtr){
		batchesPtr=&arrayGeometry[header];
		header->arrayBatches=batchesPtr;
	}
	auto &batches=*batchesPtr;
	const auto found=std::find_if(batches.begin(),batches.end(),[first](const ArrayGeometry &item){return !item.dual && item.first==first;});
	ArrayGeometry created;
	ArrayGeometry *batch=found==batches.end()?&created:&*found;
	if(batch==&created) batches.reserve(batches.size()+1);
	const bool cached=batch->buffer && batch->materials.size()==available && (!crossPipeline || !batch->payload.empty()) &&
	                  std::equal(batch->materials.begin(),batch->materials.end(),materials,equalArrayMaterial);
	const auto geometryResult=cached?Result::Ready:
		buildStaticArrayGeometry(header,first,materials,available,elements,*batch,crossPipeline!=VK_NULL_HANDLE);
	if(geometryResult!=Result::Ready){
		if(batches.empty()){
			header->arrayBatches=nil;
			arrayGeometry.erase(header);
		}
		return gStaticArrayStats.Fallback(geometryResult);
	}
	if(batch==&created){
		batches.push_back(std::move(created));
		batch=&batches.back();
	}
	submitArrayDraw({pipeline,crossPipeline,baseLayer.page,batch->buffer,batch->indexOffset,
	                 batch->payload.data(),batch->generation,elements,push,gInstanceOwner,atomic,
	                 available==1 && duplicates!=0,baseLayer.pageIndex,textures[0].samplerKey,
	                 available==1 && baseLayer.adjacentAdmitted});
	if(gvk.sunShadowsEnabled && gvk.sunBuildingShadowsEnabled)
		recordSunShadowCasterArray(batch->buffer, batch->buffer, batch->indexOffset,
		                           elements, 0, push.model, 0);
	if(available>1) gStaticArrayStats.duplicateMergedLayers+=duplicates;
	++gStaticArrayStats.batches;
	if(available<count) ++gStaticArrayStats.shortenedBatches;
	gStaticArrayStats.savedDraws+=available-1;
	gStaticArrayStats.indices+=elements;
	return available;
}

static StaticArrayBatch::Result buildStaticArrayDualGeometry(InstanceDataHeader *header,uint32 first,
                                     const ArrayMaterial *materials,unsigned count,
                                     uint32 elements,ArrayGeometry &batch)
{
	using Result=StaticArrayBatch::Result;
	const size_t maxBytes=size_t(elements)*(sizeof(WorldArrayDualVertex)+sizeof(uint32));
	if(maxBytes>ArrayGeometryUploadLimit-arrayGeometryUploadBytes || arrayGeometryBuildAttempts>=8)
		return Result::GeometryBuildBudget;
	if(header->totalNumVertex>65536) return Result::GeometryInput;
	if(maxBytes>ArrayGeometryLimit-arrayGeometryBytes+batch.bytes) return Result::GeometryMemoryLimit;
	++arrayGeometryBuildAttempts;

	const auto *src=reinterpret_cast<const WorldVertex *>(header->vertexBuffer);
	std::vector<WorldArrayDualVertex> vertices;
	std::vector<uint32> indices(elements);
	std::vector<uint32> remap(header->totalNumVertex,UINT32_MAX);
	vertices.reserve(elements);
	uint32 indexOffset=0;
	for(unsigned i=0;i<count;++i){
		const auto &mesh=header->inst[first+i];
		const auto append=[&](uint16 original){
			const uint32 vertexIndex=(uint32)vertices.size();
			const WorldVertex &sv = src[original];
			WorldPos packedPos = {};
			WorldAttrib packedAttrib = {};
			packWorldVertexToStreams(sv.position, sv.normal, sv.colour,
			                         sv.texCoord, sv.texCoord1,
			                         packedPos, packedAttrib);
			WorldArrayDualVertex vertex = {};
			memcpy(vertex.position, packedPos.position, sizeof(vertex.position));
			memcpy(vertex.normal, packedAttrib.normal, sizeof(vertex.normal));
			memcpy(vertex.colour, packedAttrib.colour, sizeof(vertex.colour));
			memcpy(vertex.texCoord, packedAttrib.texCoord, sizeof(vertex.texCoord));
			// MatFX::DUAL lightmap path forces material RGB to 1.0 (matching drawAtomicMeshes).
			vertex.materialColour[0] = vertex.materialColour[1] =
				vertex.materialColour[2] = vertex.materialColour[3] = 255;
			vertex.surface[0] = packHalf(materials[i].surface[0]);
			vertex.surface[1] = packHalf(materials[i].surface[1]);
			vertex.layer = materials[i].layer;
			vertex.texCoord1[0] = packedAttrib.texCoord1[0];
			vertex.texCoord1[1] = packedAttrib.texCoord1[1];
			vertices.push_back(vertex);
			return vertexIndex;
		};
		if(!StaticArrayBatch::RemapRange(header->indexBuffer+mesh.offset/2,mesh.numIndex,
		                               remap.data(),header->totalNumVertex,(uint32)vertices.size(),
		                               indices.data()+indexOffset,append)) return Result::GeometryInput;
		indexOffset+=mesh.numIndex;
	}
	ArrayGeometry replacement;
	replacement.first=first;
	replacement.dual=true;
	replacement.indexOffset=vertices.size()*sizeof(WorldArrayDualVertex);
	replacement.bytes=size_t(replacement.indexOffset)+indices.size()*sizeof(uint32);
	replacement.materials.assign(materials,materials+count);
	std::vector<uint8> upload(replacement.bytes);
	memcpy(upload.data(),vertices.data(),size_t(replacement.indexOffset));
	memcpy(upload.data()+replacement.indexOffset,indices.data(),indices.size()*sizeof(uint32));
	if(!uploadStaticBuffer(upload.data(),upload.size(),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
	                       &replacement.buffer,&replacement.memory)) return Result::GeometryUpload;
	replacement.generation=++nextArrayGeometryGeneration;
	retireArrayGeometry(batch);
	arrayGeometryBytes+=replacement.bytes;
	arrayGeometryBytes-=batch.bytes;
	arrayGeometryUploadBytes+=replacement.bytes;
	++gStaticArrayStats.cacheBuilds;
	batch=std::move(replacement);
	return Result::Ready;
}

static unsigned drawStaticArrayDualBatch(const Geometry *geometry,InstanceDataHeader *header,
                                         uint32 first,const PushConstants &push,
                                         const StaticMeshVisibility::Frusta *frusta)
{
	using Result=StaticArrayBatch::Result;
	if(!gvk.neoEnabled || first+1>=header->numMeshes || !header->vertexBuffer || !header->indexBuffer) return 0;
	StaticArrayTexture textures[MaxArrayMeshes];
	Raster *sharedLightmap=nil;
	unsigned count=0;
	uint32 elements=0;
	for(;count<MaxArrayMeshes && first+count<header->numMeshes;++count){
		const auto &range=header->inst[first+count];
		Raster *lm=nil;
		if(range.numIndex>MaxArrayIndices-elements || range.offset%2 ||
		   range.offset/2>header->totalNumIndex ||
		   range.numIndex>header->totalNumIndex-range.offset/2 ||
		   (frusta && !frusta->Visible(range.visibilityBounds)) ||
		   !arrayMeshTextureDual(geometry,range,textures[count],lm)) break;
		if(count==0){
			sharedLightmap=lm;
		}else if(lm!=sharedLightmap ||
		         textures[count].width!=textures[0].width ||
		         textures[count].height!=textures[0].height ||
		         textures[count].samplerKey!=textures[0].samplerKey){
			break;
		}
		elements+=range.numIndex;
	}
	if(count<2 || !sharedLightmap) return 0;

	const auto alphaFunction=gstate.alphaTestFunction;
	gstate.alphaTestFunction=ALPHAALWAYS;
	const VkPipeline pipeline=getPipeline(SHADER_WORLD_ARRAY_DUAL,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
	gstate.alphaTestFunction=alphaFunction;
	if(!pipeline) return gStaticArrayStats.Fallback(Result::PipelineUnavailable);

	const auto baseLayer=getStaticArrayLayer(textures[0],StaticArrayBatch::MaxPages,false,&textures[1]);
	if(!baseLayer.page) return gStaticArrayStats.Fallback(baseLayer.result);

	ArrayMaterial materials[MaxArrayMeshes];
	elements=0;
	unsigned available=0;
	unsigned duplicates=0;
	auto layerResult=Result::Ready;
	for(;available<count;++available){
		const auto layer=available==0?baseLayer:getStaticArrayLayer(textures[available],baseLayer.pageIndex);
		if(!layer.page){layerResult=layer.result;break;}
		auto &range=header->inst[first+available];
		fillArrayMaterial(geometry,*range.material,materials[available]);
		materials[available].colour[0]=materials[available].colour[1]=materials[available].colour[2]=1.0f;
		materials[available].layer=layer.layer;
		duplicates+=layer.duplicate;
		elements+=range.numIndex;
	}
	if(available<2) return gStaticArrayStats.Fallback(layerResult);

	auto *batchesPtr=static_cast<std::vector<ArrayGeometry> *>(header->arrayBatches);
	if(!batchesPtr){
		batchesPtr=&arrayGeometry[header];
		header->arrayBatches=batchesPtr;
	}
	auto &batches=*batchesPtr;
	const auto found=std::find_if(batches.begin(),batches.end(),[first](const ArrayGeometry &item){return item.dual && item.first==first;});
	ArrayGeometry created;
	ArrayGeometry *batch=found==batches.end()?&created:&*found;
	if(batch==&created) batches.reserve(batches.size()+1);
	const bool cached=batch->buffer && batch->materials.size()==available &&
	                  std::equal(batch->materials.begin(),batch->materials.end(),materials,equalArrayMaterial);
	const auto geometryResult=cached?Result::Ready:
		buildStaticArrayDualGeometry(header,first,materials,available,elements,*batch);
	if(geometryResult!=Result::Ready){
		if(batches.empty()){
			header->arrayBatches=nil;
			arrayGeometry.erase(header);
		}
		return gStaticArrayStats.Fallback(geometryResult);
	}
	if(batch==&created){
		batches.push_back(std::move(created));
		batch=&batches.back();
	}

	flushStaticInstances();
	const VkCommandBuffer command=gvk.frameCommands;
	const VkPipelineLayout layout=getPipelineLayout();
	const VkDeviceSize zero=0;
	VkDescriptorSet lightmapSet=getTextureDescriptor(sharedLightmap);
	bindCachedPipeline(command,pipeline);
	bindCachedVertexBuffer0(command,batch->buffer,zero);
	vkCmdBindIndexBuffer(command,batch->buffer,batch->indexOffset,VK_INDEX_TYPE_UINT32);
	gvk.bindCacheIbo=VK_NULL_HANDLE;
	bindCachedTextureSet(command,layout,baseLayer.page);
	vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,4,1,&lightmapSet,0,nil);
	vkCmdPushConstants(command,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(push),&push);
	profileArrayDraw(elements,gInstanceOwner);
	vkCmdDrawIndexed(command,elements,1,0,0,0);
	if(gvk.sunShadowsEnabled && gvk.sunBuildingShadowsEnabled)
		recordSunShadowCasterArray(batch->buffer, batch->buffer, batch->indexOffset,
		                           elements, 0, push.model, 1);

	gStaticArrayStats.duplicateMergedLayers+=duplicates;
	++gStaticArrayStats.batches;
	if(available<count) ++gStaticArrayStats.shortenedBatches;
	gStaticArrayStats.savedDraws+=available-1;
	gStaticArrayStats.indices+=elements;
	return available;
}

}

static void reclaimBindlessMegaArena(uint64 completedSerial)
{
	reclaimBindlessMegaArenaImpl(completedSerial);
}

static bool flushBindlessWorldDraws(void)
{
	return flushBindlessWorldDrawsImpl();
}

static bool flushPendingCrossArray()
{
	const bool flushed = crossArrayDrawCount != 0;
	flushCrossArrayDraws();
	// Other renderers can change graphics bindings after a public drain.
	crossBindings.Invalidate();
	return flushed;
}

void clearStaticArrayGeometry(void)
{
	clearBindlessMegaArena();
	// Called after the queue has drained on shutdown or failed submission.
	for(auto &entry:arrayGeometry){
		if(entry.first) entry.first->arrayBatches=nil;
		for(auto &batch:entry.second){
			if(batch.buffer){
				vkDestroyBuffer(gvk.device,batch.buffer,nil);
				releaseBufferMemory(batch.buffer);
			}
			if(batch.memory) vkFreeMemory(gvk.device,batch.memory,nil);
		}
	}
	arrayGeometry.clear();
	arrayGeometryBytes=0;
	for(auto &staging:crossGeometryStaging){
		if(staging.mapped) vkUnmapMemory(gvk.device,staging.memory);
		if(staging.buffer) vkDestroyBuffer(gvk.device,staging.buffer,nil);
		if(staging.memory) vkFreeMemory(gvk.device,staging.memory,nil);
		staging={};
	}
	if(crossGeometryBuffer){
		vkDestroyBuffer(gvk.device,crossGeometryBuffer,nil);
		releaseBufferMemory(crossGeometryBuffer);
	}
	if(crossGeometryMemory) vkFreeMemory(gvk.device,crossGeometryMemory,nil);
	crossGeometryBuffer=VK_NULL_HANDLE;
	crossGeometryMemory=VK_NULL_HANDLE;
	crossGeometryAllocationAttempted=false;
	crossGeometry.clear();
	crossArena={};
	crossGeometryActiveBlocks=0;
	crossGeometryBytes=0;
}

void resetStaticArrayGeometryFrame(void)
{
	crossBindings.Invalidate();
	arrayGeometryUploadBytes=0;
	arrayGeometryBuildAttempts=0;
	crossGeometryAttemptedBytes=0;
	crossGeometryBuildAttempts=0;
	// beginFrame has waited for this slot's fence before resetting allocators.
	crossArena.Reclaim(gvk.activeFrame);
	crossGeometryStaging[gvk.activeFrame].offset=0;
	++crossGeometryFrame;
}

StaticArrayBatch::Stats getStaticArrayBatchStats(void)
{
	auto stats=gStaticArrayStats;
	stats.crossFlushBreakdownSampled=crossArrayTimingSampling && gvk.frameTimestampEnabled;
	stats.geometryBytes=(uint32)arrayGeometryBytes;
	stats.geometryUploadBytes=(uint32)arrayGeometryUploadBytes;
	stats.crossCacheBytes=(uint32)crossGeometryBytes;
	stats.crossArenaBytes=crossGeometryBuffer?CrossGeometryLimit:0;
	stats.crossArenaReservedBytes=(uint32)crossArena.used.count()*StaticArrayBatch::CrossGeometryBlockBytes;
	getStaticArrayPageStats(stats);
	return stats;
}

void setCrossArrayTimingSampling(bool enabled)
{
	crossArrayTimingSampling=enabled;
}

namespace {

InstanceDataHeader *
instanceMesh(rw::ObjPipeline *, Geometry *geo)
{
	InstanceDataHeader *header = rwNewT(InstanceDataHeader, 1,
	                                    MEMDUR_EVENT | ID_GEOMETRY);
	MeshHeader *meshh = geo->meshHeader;
	geo->instData = header;
	header->platform = PLATFORM_VULKAN;
	// Custom instancers share this header but do not establish ordering bounds.
	header->orderBoundsValid = 0;
	header->backfaceCertificate = -1;
	header->backfaceOpenMaxZ = 0.0f;
	header->autoLodState = 0;
	header->occlusionSource.Reset();
	header->arrayBatches = nil;

	header->serialNumber = meshh->serialNum;
	header->numMeshes = meshh->numMeshes;
	const bool isStrip = meshh->flags == 1;
	header->primType = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	header->totalNumVertex = geo->numVertices;
	header->inst = rwNewT(InstanceData, header->numMeshes,
	                      MEMDUR_EVENT | ID_GEOMETRY);

	if(isStrip){
		// Expand static TRIANGLE_STRIP meshes into clean TRIANGLE_LIST indices
		// (skipping degenerate strip-restart triangles) so 100% of static
		// world/road/prop geometry is eligible for instancing, texture-array
		// batching, and backface culling.
		std::vector<uint16> expanded;
		expanded.reserve((size_t)meshh->totalIndices * 3);
		InstanceData *inst = header->inst;
		Mesh *mesh = meshh->getMeshes();
		for(uint32 i = 0; i < header->numMeshes; i++){
			const uint32 startIdx = (uint32)expanded.size();
			if(mesh->numIndices >= 3){
				for(uint32 t = 0; t + 2 < mesh->numIndices; t++){
					const uint16 a = mesh->indices[t];
					const uint16 b = mesh->indices[t + 1];
					const uint16 c = mesh->indices[t + 2];
					if(a == b || b == c || a == c)
						continue;
					if((t & 1) == 0){
						expanded.push_back(a);
						expanded.push_back(b);
						expanded.push_back(c);
					}else{
						expanded.push_back(a);
						expanded.push_back(c);
						expanded.push_back(b);
					}
				}
			}
			const uint32 count = (uint32)expanded.size() - startIdx;
			findMinVertAndNumVertices(count ? expanded.data() + startIdx : nil, count,
			                          &inst->minVert, &inst->numVertices);
			inst->numIndex = count;
			inst->material = mesh->material;
			inst->vertexAlpha = 0;
			inst->visibilityBounds.valid = false;
			inst->offset = startIdx * 2;
			inst->lod1Offset = inst->lod1NumIndex = 0;
			inst->lod2Offset = inst->lod2NumIndex = 0;
			mesh++;
			inst++;
		}
		header->totalNumIndex = (uint32)expanded.size();
		header->indexBuffer = header->totalNumIndex ?
			rwNewT(uint16, header->totalNumIndex, MEMDUR_EVENT | ID_GEOMETRY) : nil;
		if(header->totalNumIndex)
			memcpy(header->indexBuffer, expanded.data(), header->totalNumIndex * 2);
	}else{
		header->totalNumIndex = meshh->totalIndices;
		header->indexBuffer = rwNewT(uint16, header->totalNumIndex,
		                             MEMDUR_EVENT | ID_GEOMETRY);
		InstanceData *inst = header->inst;
		Mesh *mesh = meshh->getMeshes();
		uint32 offset = 0;
		for(uint32 i = 0; i < header->numMeshes; i++){
			findMinVertAndNumVertices(mesh->indices, mesh->numIndices,
			                          &inst->minVert, &inst->numVertices);
			inst->numIndex = mesh->numIndices;
			inst->material = mesh->material;
			inst->vertexAlpha = 0;
			inst->visibilityBounds.valid=false;
			inst->offset = offset;
			inst->lod1Offset = inst->lod1NumIndex = 0;
			inst->lod2Offset = inst->lod2NumIndex = 0;
			memcpy((uint8*)header->indexBuffer + inst->offset,
			       mesh->indices, inst->numIndex*2);
			offset += inst->numIndex*2;
			mesh++;
			inst++;
		}
	}

	// Optimize per-mesh post-transform vertex cache locality (32-entry LRU Forsyth)
	// for both expanded triangle strips and authored triangle lists.
	if(header->indexBuffer && header->totalNumVertex > 0){
		for(uint32 i = 0; i < header->numMeshes; ++i){
			const InstanceData &m = header->inst[i];
			if(m.numIndex >= 6 && (m.numIndex % 3) == 0 && (m.offset % 2) == 0 &&
			   m.offset / 2 + m.numIndex <= header->totalNumIndex){
				MeshOptimize::OptimizeVertexCacheForsyth(
					header->indexBuffer + m.offset / 2,
					m.numIndex, header->totalNumVertex);
			}
		}
	}

	header->vertexBuffer = nil;
	header->vbo = VK_NULL_HANDLE;
	header->vboAttribOffset = 0;
	header->lastInstanceFrame = 0;
	header->lastFrameDraws = 0;
	header->currentFrameDraws = 0;
	header->vboMemory = VK_NULL_HANDLE;
	header->ibo = VK_NULL_HANDLE;
	header->iboMemory = VK_NULL_HANDLE;
	header->lodIbo = VK_NULL_HANDLE;
	header->lodIboMemory = VK_NULL_HANDLE;
	header->wireIbo = VK_NULL_HANDLE;
	header->wireMemory = VK_NULL_HANDLE;

	if(header->totalNumIndex > 0)
		uploadStaticBuffer(header->indexBuffer, header->totalNumIndex*2,
		             VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		             &header->ibo, &header->iboMemory);

	return header;
}

void
instance(rw::ObjPipeline *rwpipe, Atomic *atomic)
{
	ObjPipeline *pipe = (ObjPipeline*)rwpipe;
	Geometry *geo = atomic->geometry;
	if(geo->flags & Geometry::NATIVE)
		return;

	InstanceDataHeader *header = (InstanceDataHeader*)geo->instData;
	if(geo->instData){
		if(header->serialNumber != geo->meshHeader->serialNum)
			freeInstanceData(geo);
	}

	if(geo->instData == nil){
		geo->instData = instanceMesh(rwpipe, geo);
		pipe->instanceCB(geo, (InstanceDataHeader*)geo->instData, 0);
	}else if(geo->lockedSinceInst)
		pipe->instanceCB(geo, (InstanceDataHeader*)geo->instData, 1);

	geo->lockedSinceInst = 0;
}

void
uninstance(rw::ObjPipeline *, Atomic *)
{
	assert(0 && "can't uninstance");
}

void
render(rw::ObjPipeline *rwpipe, Atomic *atomic)
{
	ObjPipeline *pipe = (ObjPipeline*)rwpipe;
	Geometry *geo = atomic->geometry;
	pipe->instance(atomic);
	if(geo->instData == nil || geo->instData->platform != PLATFORM_VULKAN)
		return;
	if(pipe->renderCB)
		pipe->renderCB(atomic, (InstanceDataHeader*)geo->instData);
}

} // namespace

static void cancelPendingAutoLod(const InstanceDataHeader *header);

void
freeInstanceData(Geometry *geometry)
{
	if(geometry->instData == nil ||
	   geometry->instData->platform != PLATFORM_VULKAN)
		return;
	InstanceDataHeader *header = (InstanceDataHeader*)geometry->instData;
	geometry->instData = nil;
	cancelPendingAutoLod(header);
	forgetStaticArrayGeometry(header);

	if(gvk.device != VK_NULL_HANDLE){
		destroyStaticBuffer(header->vbo, header->vboMemory);
		destroyStaticBuffer(header->ibo, header->iboMemory);
		destroyStaticBuffer(header->lodIbo, header->lodIboMemory);
		destroyStaticBuffer(header->wireIbo, header->wireMemory);
	}
	rwFree(header->indexBuffer);
	rwFree(header->vertexBuffer);
	rwFree(header->inst);
	rwFree(header);
}

void *
destroyNativeGeometryData(void *object, int32, int32)
{
	freeInstanceData((Geometry*)object);
	return object;
}

void
defaultInstanceCB(Geometry *geo, InstanceDataHeader *header, bool32 reinstance)
{
	if(reinstance){
		cancelPendingAutoLod(header);
		forgetStaticArrayGeometry(header);
		destroyStaticBuffer(header->lodIbo, header->lodIboMemory);
		header->autoLodState = 0;
		for(uint32 m = 0; m < header->numMeshes; ++m){
			header->inst[m].lod1Offset = header->inst[m].lod1NumIndex = 0;
			header->inst[m].lod2Offset = header->inst[m].lod2NumIndex = 0;
		}
		header->lastInstanceFrame = 0;
		header->lastFrameDraws = 0;
		header->currentFrameDraws = 0;
	}
    header->backfaceCertificate=-1;
    header->backfaceOpenMaxZ=0.0f;
    header->occlusionSource.Reset();
	const bool isPrelit = !!(geo->flags & Geometry::PRELIT);
	const bool hasNormals = !!(geo->flags & Geometry::NORMALS);
	const bool hasTexCoords = geo->numTexCoordSets > 0;

	const VkDeviceSize size =
		(VkDeviceSize)header->totalNumVertex * sizeof(WorldVertex);

	if(!reinstance){
		header->vertexBuffer = rwNewT(uint8, (uint32)size,
		                              MEMDUR_EVENT | ID_GEOMETRY);
	}else{
		// A reinstance rewrites the whole interleaved block. Doing it
		// wholesale is cheaper than tracking which of the four attributes
		// changed, because they share cache lines in this layout anyway.
		destroyStaticBuffer(header->vbo, header->vboMemory);
	}

	WorldVertex *vertices = (WorldVertex*)header->vertexBuffer;
	V3d *positions = geo->morphTargets[0].vertices;
	V3d *normals = geo->morphTargets[0].normals;
	TexCoords *texCoords = hasTexCoords ? geo->texCoords[0] : nil;
	TexCoords *texCoords1=geo->numTexCoordSets>1?geo->texCoords[1]:nil;
	RGBA *colours = isPrelit ? geo->colors : nil;
	header->orderBoundsValid = header->totalNumVertex > 0 && positions != nil;

	for(uint32 i = 0; i < header->totalNumVertex; i++){
		WorldVertex &v = vertices[i];
		v.texCoord1[0]=texCoords1?texCoords1[i].u:0.0f;
		v.texCoord1[1]=texCoords1?texCoords1[i].v:0.0f;
		v.position[0] = positions[i].x;
		v.position[1] = positions[i].y;
		v.position[2] = positions[i].z;
		for(int axis=0;axis<3;++axis){
			const float value=v.position[axis];
			if(!isfinite(value)) header->orderBoundsValid=0;
			if(i==0) header->orderMin[axis]=header->orderMax[axis]=value;
			else{
				header->orderMin[axis]=fminf(header->orderMin[axis],value);
				header->orderMax[axis]=fmaxf(header->orderMax[axis],value);
			}
		}

		if(hasNormals && normals != nil){
			v.normal[0] = normals[i].x;
			v.normal[1] = normals[i].y;
			v.normal[2] = normals[i].z;
		}else{
			// Unlit geometry still runs the lit shader; an up-facing normal
			// keeps it from going black rather than adding a shader variant.
			v.normal[0] = 0.0f;
			v.normal[1] = 0.0f;
			v.normal[2] = 1.0f;
		}

		if(colours != nil){
			v.colour[0] = colours[i].red;
			v.colour[1] = colours[i].green;
			v.colour[2] = colours[i].blue;
			v.colour[3] = colours[i].alpha;
		}else if(geo->flags & Geometry::LIGHT){
			// The vertex colour is the prelight term of RenderWare's additive
			// sum. Lit geometry without prelight has no emissive contribution
			// -- black -- and takes its brightness from ambient + directional.
			v.colour[0] = v.colour[1] = v.colour[2] = 0x00;
			v.colour[3] = 0xFF;
		}else{
			// Neither prelit nor lit: fixed function draws it full bright.
			// Cutscene character models are exactly this case; a black base
			// here renders them as silhouettes.
			v.colour[0] = v.colour[1] = v.colour[2] = 0xFF;
			v.colour[3] = 0xFF;
		}

		if(texCoords != nil){
			v.texCoord[0] = texCoords[i].u;
			v.texCoord[1] = texCoords[i].v;
		}else{
			v.texCoord[0] = 0.0f;
			v.texCoord[1] = 0.0f;
		}
	}

	// Per-mesh vertex alpha, used by the sorting code to decide whether a mesh
	// needs the transparent pass.
	if(isPrelit){
		InstanceData *inst = header->inst;
		for(uint32 m = 0; m < header->numMeshes; m++, inst++){
			inst->vertexAlpha = 0;
			for(int32 i = 0; i < inst->numVertices; i++)
				if(vertices[inst->minVert + i].colour[3] != 0xFF){
					inst->vertexAlpha = 1;
					break;
				}
		}
	}

	if(header->numMeshes>1){
		for(uint32 mesh=0;mesh<header->numMeshes;++mesh){
			InstanceData &range=header->inst[mesh];
			auto &bounds=range.visibilityBounds;
			bounds.valid=header->orderBoundsValid && range.numIndex>0;
			const uint16 *indices=header->indexBuffer+range.offset/2;
			for(uint32 i=0;bounds.valid && i<range.numIndex;++i){
				if(indices[i]>=header->totalNumVertex){
					bounds.valid=false;
					break;
				}
				for(unsigned axis=0;axis<3;++axis){
					const float value=vertices[indices[i]].position[axis];
					bounds.minimum[axis]=i?fminf(bounds.minimum[axis],value):value;
					bounds.maximum[axis]=i?fmaxf(bounds.maximum[axis],value):value;
				}
			}
		}
	}

	if(header->totalNumVertex > 0){
		// Pack GPU VBO as two split streams in one buffer:
		//   Stream 0 (binding 0): WorldPos[N] (12 B/vert) for binning/shadow passes
		//   Stream 1 (binding 1): WorldAttrib[N] (20 B/vert) for shading
		const size_t posBytes = alignUp16(size_t(header->totalNumVertex) * sizeof(WorldPos));
		const size_t attribBytes = size_t(header->totalNumVertex) * sizeof(WorldAttrib);
		const size_t gpuBytes = posBytes + attribBytes;
		std::vector<uint8> packed(gpuBytes);
		auto *dstPos = reinterpret_cast<WorldPos *>(packed.data());
		auto *dstAttrib = reinterpret_cast<WorldAttrib *>(packed.data() + posBytes);
		for(uint32 i = 0; i < header->totalNumVertex; i++){
			const WorldVertex &v = vertices[i];
			packWorldVertexToStreams(v.position, v.normal, v.colour,
			                         v.texCoord, v.texCoord1,
			                         dstPos[i], dstAttrib[i]);
		}
		header->vboAttribOffset = (VkDeviceSize)posBytes;
		uploadStaticBuffer(packed.data(), (VkDeviceSize)gpuBytes,
		             VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		             &header->vbo, &header->vboMemory);
	}else{
		header->vboAttribOffset = 0;
	}
}

void
defaultUninstanceCB(Geometry *, InstanceDataHeader *)
{
	assert(0 && "can't uninstance");
}

// Squared distance from a point to the segment ab; the per-draw glow test
// asks how close a light sits to the line of sight toward an atomic.
static float32
pointSegmentDistSq(const float32 point[3], const float32 a[3],
                   const float32 b[3])
{
	const float32 abx = b[0]-a[0], aby = b[1]-a[1], abz = b[2]-a[2];
	const float32 apx = point[0]-a[0], apy = point[1]-a[1],
	              apz = point[2]-a[2];
	const float32 abLenSq = abx*abx + aby*aby + abz*abz;
	float32 t = abLenSq > 0.0f ?
		(apx*abx + apy*aby + apz*abz)/abLenSq : 0.0f;
	if(t < 0.0f) t = 0.0f;
	if(t > 1.0f) t = 1.0f;
	const float32 dx = apx - abx*t, dy = apy - aby*t, dz = apz - abz*t;
	return dx*dx + dy*dy + dz*dz;
}

// Shared by the default and skin pipelines: same material walk, same state,
// only the shader variant and the extra bone descriptor differ. boneOffset is
// nil for unskinned geometry.
static uint32
selectAtomicAlphaPasses(const InstanceData *inst,const Material *material,
                       const Raster *raster,const Geometry *geometry,uint32 shader,
                       const uint32 *boneOffset,bool gsSplit,bool vehicleSplit,
                       bool textureAlpha,float reference,uint32 *uploadedPasses=nullptr)
{
	if(!gsSplit||vehicleSplit||vehicleAlphaPass||dynamicObjectPass||
	   shader!=SHADER_WORLD||boneOffset!=nil||inst->vertexAlpha||
	   gstate.alphaTestFunction==ALPHAALWAYS)
		return UniformAlphaPolicy::Both;
	// Transparent border samples can vary alpha even for an opaque image or
	// the white fallback. Test actual state, including inherited sampler state.
	const uint32 u=gstate.textureAddressU,v=gstate.textureAddressV;
	if((u!=Texture::WRAP&&u!=Texture::MIRROR&&u!=Texture::CLAMP)||
	   (v!=Texture::WRAP&&v!=Texture::MIRROR&&v!=Texture::CLAMP))
		return UniformAlphaPolicy::Both;
	// OFF restores the pre-extension texture-alpha path before proof/counters.
	// Existing uniform-alpha and opaque-world optimizations stay independent.
	if(textureAlpha && !gMaskedAlphaPassSkipEnabled) return UniformAlphaPolicy::Both;
	// Match the actual shader multiplier, including ignored material colour
	// without MODULATE. Constant vertex alpha is one after the guard above.
	const float alpha=material&&(geometry->flags&Geometry::MODULATE)?
		material->color.alpha/255.0f:1.0f;
	if(textureAlpha){
		++gAlphaBoundStats.candidates;
		if(!rasterHasNormalizedAlpha(raster)) return UniformAlphaPolicy::Both;
		// UNORM texture alpha (including filtered/mipped samples) is in [0,1].
		// Hence fragColour.a * texColour.a <= material alpha. Preserve the
		// original faint pass and its discard/blend/depth/motion behaviour.
		const uint32 passes=UniformAlphaPolicy::FromUpperBound(alpha,reference);
		if(passes==UniformAlphaPolicy::Faint){
			++gAlphaBoundStats.solidPassesSkipped;
			gAlphaBoundStats.indicesSkipped+=inst->numIndex;
		}else if(uploadedPasses){
			const auto *native=PLUGINOFFSET(VulkanRaster,raster,nativeRasterOffset);
			if(native->nativeAssetAlpha)
				*uploadedPasses=UniformAlphaPolicy::FromUploadedRange(native->uploadedAlpha,
					unsigned(native->numLevels),alpha,reference);
		}
		return passes;
	}
	// A false alpha hint from an unsupported/subraster is not proof of
	// uniform sampled alpha. Untextured draws bind the opaque white texture.
	if(raster!=nil&&
	   (raster->platform!=PLATFORM_VULKAN||
	    (raster->type&0xF)!=Raster::TEXTURE||
	    (raster->parent!=nil&&raster->parent!=raster)))
		return UniformAlphaPolicy::Both;
	// Existing uniform-alpha path: vertex and texture alpha are both one.
	return UniformAlphaPolicy::Select(alpha,reference);
}

static bool
useOpaqueWorldPipeline(const InstanceData *inst,const Material *material,
                      const Raster *raster,const Geometry *geometry,uint32 shader,
                      const uint32 *boneOffset,bool gsSplit,bool wantsBlend,
                      bool textureAlpha)
{
	if(!getOpaqueWorldAlphaFastPathEnabled()||gsSplit||wantsBlend||gstate.vertexAlphaEnabled)
		return false;
	// Probe the same conservative opacity/threshold proof without enabling a
	// split. This draw uses the normal positive alphaTestRef, not gsAlphaTestRef.
	return selectAtomicAlphaPasses(inst,material,raster,geometry,shader,boneOffset,
		true,false,textureAlpha,gstate.alphaTestRef/255.0f)==UniformAlphaPolicy::Solid;
}

static bool
sameOpaqueBatchMaterial(const Material *a,const Material *b)
{
	if(!a || !b || MatFX::get(a) || MatFX::get(b)) return false;
	return a->texture==b->texture &&
		a->color.red==b->color.red && a->color.green==b->color.green &&
		a->color.blue==b->color.blue && a->color.alpha==255 && b->color.alpha==255 &&
		a->surfaceProps.ambient==b->surfaceProps.ambient &&
		a->surfaceProps.diffuse==b->surfaceProps.diffuse &&
		a->surfaceProps.specular==b->surfaceProps.specular;
}

static bool
sameOpaqueBatchMaterialOrDual(const Material *a,const Material *b)
{
	if(sameOpaqueBatchMaterial(a,b)) return true;
	if(!a || !b || !gvk.neoEnabled) return false;
	MatFX *fxA=MatFX::get(a),*fxB=MatFX::get(b);
	if(!fxA || !fxB) return false;
	if(fxA->getEffects(a)!=MatFX::DUAL || fxB->getEffects(b)!=MatFX::DUAL) return false;
	if(fxA->getDualTexture()!=fxB->getDualTexture()) return false;
	return a->texture==b->texture &&
		a->color.red==b->color.red && a->color.green==b->color.green &&
		a->color.blue==b->color.blue && a->color.alpha==255 && b->color.alpha==255 &&
		a->surfaceProps.ambient==b->surfaceProps.ambient &&
		a->surfaceProps.diffuse==b->surfaceProps.diffuse &&
		a->surfaceProps.specular==b->surfaceProps.specular;
}

static StaticInstances::Bounds staticInstanceBounds(const InstanceDataHeader *header,const PushConstants &push){
	StaticInstances::Bounds out;
	if(!header->orderBoundsValid)return out;
	const uint32 dimension=gvk.sceneWidth<gvk.sceneHeight?gvk.sceneWidth:gvk.sceneHeight;
	if(!dimension)return out;
	const float padding=2.0f/dimension;
	float model[16];memcpy(model,push.model,64);model[3]=model[7]=model[11]=0;model[15]=1;
	const float sx=header->orderMax[0]-header->orderMin[0];
	const float sy=header->orderMax[1]-header->orderMin[1];
	const float sz=header->orderMax[2]-header->orderMin[2];
	const SceneData *scene=getSceneData();
	for(unsigned eye=0;eye<2;++eye){
		float clip[16];multiplyMatrix(clip,scene->viewProj[eye],model);
		float b[4],dx[4],dy[4],dz[4];
		for(unsigned r=0;r<4;++r){
			b[r]=clip[r]*header->orderMin[0]+clip[4+r]*header->orderMin[1]+clip[8+r]*header->orderMin[2]+clip[12+r];
			dx[r]=clip[r]*sx;
			dy[r]=clip[4+r]*sy;
			dz[r]=clip[8+r]*sz;
		}
		out.left[eye]=out.bottom[eye]=out.depth.nearDepth[eye]=1e30f;
		out.right[eye]=out.top[eye]=out.depth.farDepth[eye]=-1e30f;
		for(unsigned corner=0;corner<8;++corner){
			const float mx=(corner&1)?dx[0]:0.0f,my=(corner&2)?dy[0]:0.0f,mz=(corner&4)?dz[0]:0.0f;
			const float c0=b[0]+mx+my+mz;
			const float c1=b[1]+((corner&1)?dx[1]:0.0f)+((corner&2)?dy[1]:0.0f)+((corner&4)?dz[1]:0.0f);
			const float c2=b[2]+((corner&1)?dx[2]:0.0f)+((corner&2)?dy[2]:0.0f)+((corner&4)?dz[2]:0.0f);
			const float c3=b[3]+((corner&1)?dx[3]:0.0f)+((corner&2)?dy[3]:0.0f)+((corner&4)?dz[3]:0.0f);
			if(!isfinite(c3)||c3<=0.001f)return out;
			const float invW=1.0f/c3;
			const float x=c0*invW,y=c1*invW,z=c2*invW;
			if(!isfinite(x)||!isfinite(y)||!isfinite(z)||z<0||z>1)return out;
			out.left[eye]=fminf(out.left[eye],x);out.right[eye]=fmaxf(out.right[eye],x);
			out.bottom[eye]=fminf(out.bottom[eye],y);out.top[eye]=fmaxf(out.top[eye],y);
			out.depth.nearDepth[eye]=fminf(out.depth.nearDepth[eye],z);
			out.depth.farDepth[eye]=fmaxf(out.depth.farDepth[eye],z);
		}
		out.left[eye]-=padding;out.right[eye]+=padding;
		out.bottom[eye]-=padding;out.top[eye]+=padding;
	}
	out.valid=true;return out;
}

static bool
isBackfaceOpaqueMesh(const InstanceData &mesh)
{
    Material *m=mesh.material;
    if(!m||mesh.vertexAlpha||m->color.alpha!=255)
        return false;
    const int32 fxEffects=MatFX::getEffects(m);
    if(fxEffects!=MatFX::NOTHING && fxEffects!=MatFX::DUAL)
        return false;
    Raster *r=m->texture?m->texture->raster:nil;
    if(r&&(r->platform!=PLATFORM_VULKAN||(r->type&0xF)!=Raster::TEXTURE||
        (r->parent&&r->parent!=r)||rasterHasAlpha(r)))
        return false;
    if(m->texture){
        const uint32 u=m->texture->getAddressU(),v=m->texture->getAddressV();
        if((u!=Texture::WRAP&&u!=Texture::MIRROR&&u!=Texture::CLAMP)||
           (v!=Texture::WRAP&&v!=Texture::MIRROR&&v!=Texture::CLAMP))
            return false;
    }
    return true;
}

static bool
worldBackfaceAtomic(Atomic *atomic,Geometry *geometry,InstanceDataHeader *header,
                    uint32 shader,const uint32 *bones,const float *model,const float *object,
                    bool needsAuxCapture)
{
    if(gstate.cullMode!=CULLNONE||needsAuxCapture||shader!=SHADER_WORLD||bones||
       dynamicObjectPass||vehicleAlphaPass||
       gInstanceOwner.entityClass!=0||gInstanceOwner.model<0||
       (gInstanceOwner.flags&DrawProfile::Distance)||
       !gvk.firstPersonActive||!gvk.stereoCullPlanesValid||gvk.wristPanelOffscreen||
       gvk.im3dWaterDraw||
       !OpaqueOrder::IsDefaultCallback(atomic->renderCB,Atomic::defaultRenderCB,gOpaqueOrderDefaultWrapper)||
       geometry->numMorphTargets!=1||geometry->lockedSinceInst||
       (geometry->flags&Geometry::NATIVE)||header->primType!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST){
        ++gWorldBackfaceStats.rejectState;return false;
    }
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
    if(gvk.debugVizActive){++gWorldBackfaceStats.rejectState;return false;}
#endif
    auto *base=atomic->getPipeline();
    if(!base||base->platform!=PLATFORM_VULKAN||
       ((ObjPipeline*)base)->instanceCB!=defaultInstanceCB||
       ((ObjPipeline*)base)->renderCB!=defaultRenderCB){
        ++gWorldBackfaceStats.rejectState;return false;
    }
    if(header->backfaceCertificate==0){
        ++gWorldBackfaceStats.rejectGeometry;return false;
    }
    // Check that at least one submesh is unconditionally opaque before certifying;
    // drawAtomicMeshes applies CULLBACK only to individual opaque submeshes.
    bool hasOpaqueMesh=false;
    for(uint32 i=0;i<header->numMeshes;++i){
        if(isBackfaceOpaqueMesh(header->inst[i])){
            hasOpaqueMesh=true;break;
        }
    }
    if(!hasOpaqueMesh){
        ++gWorldBackfaceStats.rejectState;return false;
    }
    if(!WorldBackface::PositiveTransform(model)){
        ++gWorldBackfaceStats.rejectTransform;return false;
    }
    // Atomic::getWorldBoundingSphere does not account for scaling. Transform
    // the certified vertex AABB instead, conservatively enclosing every corner.
    float centre[3]={},extent[3]={};
    if(!header->orderBoundsValid){++gWorldBackfaceStats.rejectView;return false;}
    for(unsigned row=0;row<3;++row){
        centre[row]=object[12+row];
        for(unsigned axis=0;axis<3;++axis){
            const float mid=(header->orderMin[axis]+header->orderMax[axis])*0.5f;
            const float half=(header->orderMax[axis]-header->orderMin[axis])*0.5f;
            centre[row]+=object[axis*4+row]*mid;
            extent[row]+=fabsf(object[axis*4+row])*half;
        }
    }
    const float radius=sqrtf(extent[0]*extent[0]+extent[1]*extent[1]+extent[2]*extent[2]);
    const bool viewerOutside = WorldBackface::ViewerOutside(gvk.fpHeadWorld,centre,radius) ||
        WorldBackface::ViewerOutsideBox(gvk.fpHeadWorld,centre,extent);
    const bool viewerAbove = std::isfinite(gvk.fpHeadWorld[2]) &&
        std::isfinite(centre[2]) && std::isfinite(extent[2]) &&
        gvk.fpHeadWorld[2] > centre[2] + extent[2] + 0.10f;
    if(!viewerOutside && !viewerAbove){
        ++gWorldBackfaceStats.rejectView;return false;
    }
    if(header->backfaceCertificate<0){
        const auto start=std::chrono::steady_clock::now();
        ++gWorldBackfaceStats.certifications;
        header->backfaceCertificate=0;
        header->backfaceOpenMaxZ=0.0f;
        try {
            if(header->vertexBuffer&&header->indexBuffer){
                const auto *v=(const WorldVertex*)header->vertexBuffer;
                auto pos = [&](unsigned i){
                    return WorldBackface::Point{v[i].position[0],v[i].position[1],v[i].position[2]};
                };
                bool allOpaque=true;
                for(uint32 i=0;i<header->numMeshes;++i){
                    if(!isBackfaceOpaqueMesh(header->inst[i])){allOpaque=false;break;}
                }
                const uint16_t *certIndices=header->indexBuffer;
                uint32 certCount=header->totalNumIndex;
                std::vector<uint16_t> opaqueIndices;
                if(!allOpaque){
                    opaqueIndices.reserve(header->totalNumIndex);
                    for(uint32 i=0;i<header->numMeshes;++i){
                        const auto &mesh=header->inst[i];
                        if(!isBackfaceOpaqueMesh(mesh))continue;
                        if((mesh.offset&1)||mesh.offset/2>header->totalNumIndex||
                           mesh.numIndex>header->totalNumIndex-mesh.offset/2){
                            opaqueIndices.clear();break;
                        }
                        const uint16_t *src=header->indexBuffer+mesh.offset/2;
                        opaqueIndices.insert(opaqueIndices.end(),src,src+mesh.numIndex);
                    }
                    certIndices=opaqueIndices.empty()?nullptr:opaqueIndices.data();
                    certCount=uint32(opaqueIndices.size());
                }
                double openMaxZ=0.0;
                if(!certIndices||!certCount){
                    header->backfaceCertificate=0;
                }else if(WorldBackface::ClosedOutward(header->totalNumVertex,certCount,certIndices,pos)){
                    header->backfaceCertificate=1;
                }else if(WorldBackface::OpenBottomOutward(header->totalNumVertex,certCount,certIndices,pos,openMaxZ)){
                    header->backfaceCertificate=3;
                    header->backfaceOpenMaxZ=float32(openMaxZ);
                }else if(WorldBackface::UpwardOpenSurface(header->totalNumVertex,certCount,certIndices,pos)){
                    header->backfaceCertificate=2;
                }
            }
        }catch(const std::bad_alloc&){ /* original two-sided rendering */ }
        gWorldBackfaceStats.certifyMs+=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-start).count();
    }
    if(header->backfaceCertificate==1){
        if(!viewerOutside){++gWorldBackfaceStats.rejectView;return false;}
        return true;
    }
    if(header->backfaceCertificate==2){
        if(!viewerAbove){++gWorldBackfaceStats.rejectView;return false;}
        return true;
    }
    if(header->backfaceCertificate==3){
        if(!viewerOutside){++gWorldBackfaceStats.rejectView;return false;}
        const float midX=(header->orderMin[0]+header->orderMax[0])*0.5f;
        const float halfX=(header->orderMax[0]-header->orderMin[0])*0.5f;
        const float midY=(header->orderMin[1]+header->orderMax[1])*0.5f;
        const float halfY=(header->orderMax[1]-header->orderMin[1])*0.5f;
        const float bMidZ=(header->orderMin[2]+header->backfaceOpenMaxZ)*0.5f;
        const float bHalfZ=fabsf(header->backfaceOpenMaxZ-header->orderMin[2])*0.5f;
        const float worldOpenMaxZ=object[14]+object[2]*midX+object[6]*midY+object[10]*bMidZ+
            fabsf(object[2])*halfX+fabsf(object[6])*halfY+fabsf(object[10])*bHalfZ;
        if(!std::isfinite(worldOpenMaxZ)||!std::isfinite(gvk.fpHeadWorld[2])||
           gvk.fpHeadWorld[2]<=worldOpenMaxZ+0.15f){
            ++gWorldBackfaceStats.rejectView;return false;
        }
        return true;
    }
    ++gWorldBackfaceStats.rejectGeometry;return false;
}

struct DebugWireDraw {
    VkPipeline pipeline;
    VkBuffer vertices,indices;
    VkDeviceSize attribOffset;
    VkDescriptorSet texture,neo[2];
    PushConstants push;
    uint32 first,count,bone,flags;
    bool skinned;
};
static std::vector<DebugWireDraw> debugWireDraws;
void discardDebugWires(void) { debugWireDraws.clear(); }
void flushDebugWires(void)
{
    if(debugWireDraws.empty()) return;
    flushStaticInstances();
    const auto commandBuffer=gvk.frameCommands;
    const auto layout=getPipelineLayout();
    const auto scene=getSceneDescriptor();
    vkCmdBindDescriptorSets(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&scene,0,nil);
    for(const auto &draw:debugWireDraws){
        const VkDeviceSize offset=0;
        vkCmdBindPipeline(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.pipeline);
        if(!draw.skinned && draw.attribOffset != 0){
            const VkBuffer vbos[2]={draw.vertices,draw.vertices};
            const VkDeviceSize offs[2]={0,draw.attribOffset};
            vkCmdBindVertexBuffers(commandBuffer,0,2,vbos,offs);
        }else{
            vkCmdBindVertexBuffers(commandBuffer,0,1,&draw.vertices,&offset);
        }
        vkCmdBindIndexBuffer(commandBuffer,draw.indices,0,VK_INDEX_TYPE_UINT16);
        vkCmdBindDescriptorSets(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,1,1,&draw.texture,0,nil);
        if(draw.skinned){
            const auto bones=getBoneDescriptor();
            vkCmdBindDescriptorSets(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,2,1,&bones,1,&draw.bone);
        }
        if(draw.neo[0] && draw.neo[1])
            vkCmdBindDescriptorSets(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,4,2,draw.neo,0,nil);
        vkCmdPushConstants(commandBuffer,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(draw.push),&draw.push);
        countGpuProfileDraw(draw.count,VK_PRIMITIVE_TOPOLOGY_LINE_LIST,draw.flags);
        vkCmdDrawIndexed(commandBuffer,draw.count,1,draw.first,0,0);
    }
    debugWireDraws.clear();
}

// Reuse the original vertex stream and bone descriptor for animated wires.
static void DrawDebugEdges(VkCommandBuffer commandBuffer, InstanceDataHeader *header,
    InstanceData *inst, uint32 shader, const PushConstants &push,
    VkDescriptorSet texture, const uint32 *boneOffset, const VkDescriptorSet *neo, uint32 flags)
{
    if(header->wireIbo == VK_NULL_HANDLE){
        std::vector<uint16_t> edges;
        for(uint32 i=0; i<header->numMeshes; ++i){
            auto &mesh=header->inst[i];
            mesh.wireOffset=(uint32)edges.size();
            DebugVisualization::AppendEdges(header->indexBuffer+mesh.offset/2,
                mesh.numIndex, header->primType==VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, edges);
            mesh.wireCount=(uint32)edges.size()-mesh.wireOffset;
        }
        if(edges.empty() || !uploadStaticBuffer(edges.data(), edges.size()*sizeof(uint16),
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &header->wireIbo, &header->wireMemory)) return;
    }
    if(!inst->wireCount) return;
    const auto saved=gstate;
    gstate.vertexAlphaEnabled=0;
    gstate.alphaTestFunction=ALPHAALWAYS;
    gstate.zWriteEnabled=0;
    if(DebugVisualization::IsHiddenWire()) gstate.zTestEnabled=1;
    const VkPipeline pipeline=getPipeline(shader, VK_PRIMITIVE_TOPOLOGY_LINE_LIST);
    gstate=saved;
    if(!pipeline) return;
    PushConstants wire=push;
    wire.surfaceProps[0]=-999.0f; // fragment wire marker; keep the 128-byte layout
    if(DebugVisualization::IsHiddenWire()){
        // Save values, not entity/geometry pointers: streaming can retire an object
        // before the frame ends. GPU buffers already have fence-based retirement.
        debugWireDraws.push_back({pipeline,header->vbo,header->wireIbo,
            shader==SHADER_WORLD?header->vboAttribOffset:0,texture,{neo[0],neo[1]},
            wire,inst->wireOffset,inst->wireCount,boneOffset?*boneOffset:0,flags,boneOffset!=nil});
        return;
    }
    vkCmdBindPipeline(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    vkCmdBindIndexBuffer(commandBuffer,header->wireIbo,0,VK_INDEX_TYPE_UINT16);
    vkCmdPushConstants(commandBuffer,getPipelineLayout(),
        VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(wire),&wire);
    countGpuProfileDraw(inst->wireCount,VK_PRIMITIVE_TOPOLOGY_LINE_LIST,flags);
    vkCmdDrawIndexed(commandBuffer,inst->wireCount,1,inst->wireOffset,0,0);
    vkCmdBindIndexBuffer(commandBuffer,header->ibo,0,VK_INDEX_TYPE_UINT16);
}

static bool
containsSubstringCI(const char *haystack, const char *needle)
{
	if(!haystack || !needle || !*needle)
		return false;
	for(const char *h = haystack; *h; ++h){
		const char *a = h;
		const char *b = needle;
		while(*a && *b){
			unsigned char ca = (unsigned char)*a;
			unsigned char cb = (unsigned char)*b;
			if(ca >= 'A' && ca <= 'Z') ca += 32;
			if(cb >= 'A' && cb <= 'Z') cb += 32;
			if(ca != cb) break;
			++a; ++b;
		}
		if(!*b) return true;
	}
	return false;
}

// Excludes non-road building surfaces (grass, dirt, rocks, roofs, wood,
// elevated metro tracks/girders, awnings, signs, windows, walls) so wet-road
// puddle reflections apply seamlessly across BOTH CTreadable and CBuilding
// road/pavement chunks without affecting natural terrain or structures.
static bool
isWetRoadEligibleTexture(const Texture *tex)
{
	if(tex == nil || tex->name[0] == '\0')
		return false;
	static const char *const kExcluded[] = {
		"grass", "lawn", "turf", "dirt", "mud", "sand", "soil",
		"bush", "leaf", "leaves", "tree", "hedge", "veg", "foliage", "moss", "weed",
		"rock", "cliff", "boulder", "gravel", "rubble",
		"roof", "shingle", "wood", "plank", "board", "crate",
		"cloth", "awning", "canopy", "carpet", "rug",
		"metal", "steel", "girder", "rail", "track", "train", "subway",
		"sign", "neon", "glass", "window", "door", "brick", "wall", "fence",
		"water", "billboard", "poster", "shop", "store",
		"lamp", "post", "pole", "pillar", "column"
	};
	for(size_t i = 0; i < sizeof(kExcluded)/sizeof(kExcluded[0]); ++i){
		if(containsSubstringCI(tex->name, kExcluded[i]))
			return false;
	}
	return true;
}

void
drawAtomicMeshes(Atomic *atomic, InstanceDataHeader *header, uint32 shader,
                 const uint32 *boneOffset, int32 precomputedNeedsAux)
{
	flushImmediateBatch();
	VkCommandBuffer commandBuffer = gvk.frameCommands;

	PushConstants push;
	Matrix *ltm = atomic->getFrame()->getLTM();
	// rw::Matrix is 3 rights/ups/ats plus a position, stored without the
	// fourth column; expand it into a column-major 4x4.
	float32 objectToWorld[16];
	objectToWorld[0]  = ltm->right.x; objectToWorld[1]  = ltm->right.y;
	objectToWorld[2]  = ltm->right.z; objectToWorld[3]  = 0.0f;
	objectToWorld[4]  = ltm->up.x;    objectToWorld[5]  = ltm->up.y;
	objectToWorld[6]  = ltm->up.z;    objectToWorld[7]  = 0.0f;
	objectToWorld[8]  = ltm->at.x;    objectToWorld[9]  = ltm->at.y;
	objectToWorld[10] = ltm->at.z;    objectToWorld[11] = 0.0f;
	objectToWorld[12] = ltm->pos.x;   objectToWorld[13] = ltm->pos.y;
	objectToWorld[14] = ltm->pos.z;   objectToWorld[15] = 1.0f;
	// Carry the current camera into the draw, so the shader's single per-eye
	// matrix is all that is left to apply. Done here rather than in the scene
	// block because the camera can change again before the frame is submitted.
	multiplyMatrix(push.model, gvk.worldToPlay, objectToWorld);
	Geometry *geometry = atomic->geometry;
	// Vice City's static world is prelit and has LIGHT unset. Peds, vehicles,
	// held weapons and their moving parts use dynamic lighting, which gives us
	// a conservative backend-level dynamic-object classifier without exposing
	// game entity types to librw.
	// Do not infer motion from Geometry::LIGHT: some static road/building
	// sectors carry that flag and produced alternating diagnostic triangles.
	// Game entities mark their synchronous clump explicitly; deferred vehicle
	// glass/body alpha atomics use the dedicated vehicle pass; skinned peds are
	// always persistent dynamic geometry.
	packAtomicRootMotion(atomic,
		dynamicObjectPass || vehicleAlphaPass || shader == SHADER_SKIN, push);

	// Lighting, resolved per atomic exactly as gl3's lightingCB does: world
	// geometry is unlit (prelight only), peds and vehicles take the world's
	// ambient plus its first directional -- Vice City registers exactly one.
	push.ambientLight[0] = push.ambientLight[1] = push.ambientLight[2] = 0.0f;
	// w carries the fog switch for this draw. The game turns fog on for the
	// world and off for the sky, the water and anything it wants left flat,
	// and the scene block is uploaded once a frame, so the per-draw state
	// has to travel with the draw.
	push.ambientLight[3] = gstate.fogEnabled ? 1.0f : 0.0f;
	push.lightDirColour[0] = 0.0f;
	push.lightDirColour[1] = 0.0f;
	push.lightDirColour[2] = 1.0f;
	push.lightDirColour[3] = 0.0f;	// packed RGBA8 black: no directional
	if((geometry->flags & Geometry::LIGHT) && engine->currentWorld != nil){
		Light *directionals[8];
		WorldLights lights;
		memset(&lights, 0, sizeof(lights));
		lights.directionals = directionals;
		lights.numDirectionals = 8;
		((World*)engine->currentWorld)->enumerateLights(atomic, &lights);

		push.ambientLight[0] = lights.ambient.red;
		push.ambientLight[1] = lights.ambient.green;
		push.ambientLight[2] = lights.ambient.blue;

		if(lights.numDirectionals > 0 && (geometry->flags & Geometry::NORMALS)){
			Light *sun = directionals[0];
			const V3d &at = sun->getFrame()->getLTM()->at;
			// The shader's normals are in play space (push.model includes the
			// camera), so the direction has to be rotated the same way or the
			// dot product compares vectors from two different spaces.
			const float32 *wp = gvk.worldToPlay;
			push.lightDirColour[0] = wp[0]*at.x + wp[4]*at.y + wp[8]*at.z;
			push.lightDirColour[1] = wp[1]*at.x + wp[5]*at.y + wp[9]*at.z;
			push.lightDirColour[2] = wp[2]*at.x + wp[6]*at.y + wp[10]*at.z;
			RGBAf sunColour = sun->color;
			clamp(&sunColour);
			const uint32 packed =
				(uint32)(sunColour.red   * 255.0f) |
				(uint32)(sunColour.green * 255.0f) << 8 |
				(uint32)(sunColour.blue  * 255.0f) << 16 |
				0xFF000000u;
			memcpy(&push.lightDirColour[3], &packed, sizeof(packed));
		}
	}

	// Neo road gloss needs a world light even on prelit geometry. The normal
	// lighting path above requires LIGHT and NORMALS; enumerateLights also
	// omits directionals without normals. Leaving the default (0,0,1) here
	// pins the gloss highlight to the player's play-space forward direction.
	// RenderRoads disables LIGHTATOMICS on the sun to suppress base lighting,
	// so this lookup must also ignore that flag. LightsCreate registers the
	// primary sun before the extra directionals; its frame stays world aligned.
	// Read only the direction: unlit geometry must keep black diffuse/ambient.
	if(gvk.neoEnabled && push.lightDirColour[3] == 0.0f && engine->currentWorld != nil){
		World *world = (World*)engine->currentWorld;
		FORLIST(lnk, world->globalLights){
			Light *sun = Light::fromWorld(lnk);
			if(sun->getType() != Light::DIRECTIONAL)
				continue;
			const V3d &at = sun->getFrame()->getLTM()->at;
			const float32 *wp = gvk.worldToPlay;
			push.lightDirColour[0] = wp[0]*at.x + wp[4]*at.y + wp[8]*at.z;
			push.lightDirColour[1] = wp[1]*at.x + wp[5]*at.y + wp[9]*at.z;
			push.lightDirColour[2] = wp[2]*at.x + wp[6]*at.y + wp[10]*at.z;
			break;
		}
	}

	// Which of the frame's dynamic lights are worth this atomic's pixels,
	// decided once per draw so the fragment loop is only ever paid where a
	// light can actually land: a sphere overlap for the surface term, and for
	// the air glow a light near the eye-to-atomic segment, because the glow
	// shows on geometry far behind the source. Most draws end up with no bits
	// set and the shader skips the whole block.
	uint32 lightMask = 0;
	uint32 ownVehicleBit = 0;
	// The near water renders as atomics (the wavy and mask patches), so the
	// water bit has to travel this path too, not only vkim's.
	const uint32 waterBit =
		gvk.modernWater && gvk.im3dWaterDraw ? 0x1000000u : 0u;
	uint32 wetRoadBaseBit = 0u;
	if(gvk.wetRoadDraw && gvk.wetRoadStrength > 0.001f &&
	   gstate.zWriteEnabled && waterBit == 0u){
		for(uint32 m = 0; m < header->numMeshes; ++m){
			Material *mat = header->inst[m].material;
			if(mat != nil && mat->color.alpha == 255 &&
			   isWetRoadEligibleTexture(mat->texture)){
				wetRoadBaseBit = 0x4000000u;
				break;
			}
		}
	}
	const bool32 testOwnVehicle = gvk.playerVehicleActive &&
		carReflectionsActive() && gvk.carReflectionSsr > 0.0f;
	if(gvk.pointLightCount > 0 || testOwnVehicle){
		const Sphere *bounds = atomic->getWorldBoundingSphere();
		if(testOwnVehicle){
			// Every atomic centre of the occupied vehicle -- doors and
			// bumpers included -- lies inside its model bounding sphere;
			// the margin covers the one simulation step between where the
			// game reported the vehicle and where it renders.
			const float32 vx =
				bounds->center.x - gvk.playerVehiclePos[0];
			const float32 vy =
				bounds->center.y - gvk.playerVehiclePos[1];
			const float32 vz =
				bounds->center.z - gvk.playerVehiclePos[2];
			const float32 reach = gvk.playerVehicleRadius + 0.75f;
			if(vx*vx + vy*vy + vz*vz < reach*reach)
				ownVehicleBit = 0x800000u;
		}
		for(uint32 i = 0; i < gvk.pointLightCount; i++){
			const PointLight &light = gvk.pointLights[i];
			const float32 dx = bounds->center.x - light.position[0];
			const float32 dy = bounds->center.y - light.position[1];
			const float32 dz = bounds->center.z - light.position[2];
			const float32 reach = bounds->radius + light.radius;
			if(dx*dx + dy*dy + dz*dz < reach*reach){
				if(i < 8)
					lightMask |= 1u<<i;
				else
					lightMask |= 0x2000000u;
			}
			if(gvk.pointLightGlowStrength > 0.0f){
				// Matches the shader's glow radius of 0.4 of the light's.
				const float32 glowReach =
					bounds->radius + light.radius*0.4f;
				if(pointSegmentDistSq(light.position, gvk.cameraWorldPos,
				                      &bounds->center.x) <
				   glowReach*glowReach){
					if(i < 8)
						lightMask |= 1u<<(8+i);
					else
						lightMask |= 0x2000000u;
				}
			}
		}
	}

	// The cache is local to this atomic: no other command writer runs between
	// its meshes. Dynamic/skinned/vehicle paths retain their original binds.
	const bool needsAuxCapture = precomputedNeedsAux >= 0 ? (precomputedNeedsAux != 0) :
		(auxiliaryCaptureNeedsAtomic(atomic) != 0);
	const bool shadowOnly = (gvk.sunShadowOnlyPass != 0);
	bool mirrorOnly = false;
	if(!shadowOnly && needsAuxCapture && !fullSceneAuxiliaryCaptureActive() &&
	   gvk.firstPersonActive && gvk.stereoCullPlanesValid && gvk.viewCount == 2 &&
	   boneOffset == nil && header->orderBoundsValid && !gvk.wristPanelOffscreen){
		float32 worldCorners[8][3];
		for(int c = 0; c < 8; ++c){
			const float32 lx = (c & 1) ? header->orderMax[0] : header->orderMin[0];
			const float32 ly = (c & 2) ? header->orderMax[1] : header->orderMin[1];
			const float32 lz = (c & 4) ? header->orderMax[2] : header->orderMin[2];
			worldCorners[c][0] = objectToWorld[0]*lx + objectToWorld[4]*ly + objectToWorld[8]*lz + objectToWorld[12];
			worldCorners[c][1] = objectToWorld[1]*lx + objectToWorld[5]*ly + objectToWorld[9]*lz + objectToWorld[13];
			worldCorners[c][2] = objectToWorld[2]*lx + objectToWorld[6]*ly + objectToWorld[10]*lz + objectToWorld[14];
		}
		if(!isFirstPersonWorldBoxVisibleInStereo(worldCorners, 0.15f))
			mirrorOnly = true;
	}
	const bool skipMainPass = mirrorOnly || shadowOnly;
    const bool backfaceAtomic=!skipMainPass && gWorldBackfaceEnabled && worldBackfaceAtomic(
        atomic,geometry,header,shader,boneOffset,push.model,objectToWorld,needsAuxCapture);
	const bool cacheBindings = !shadowOnly && shader == SHADER_WORLD && boneOffset == nil &&
		!dynamicObjectPass && !vehicleAlphaPass;
	// Static buildings/props untouched by dynamic lights, reflections, water, or
	// wet-road puddles produce identical output without world-effects shading,
	// so keep instancing, foliage cutout, and static array batching active even
	// when Car Reflections, Modern Water, or Dynamic Lights are enabled globally.
	// Original Xbox Neo effects are gated per-mesh below so mixed buildings and
	// MatFX::DUAL lightmapped meshes retain StaticArrayBatch/StaticInstances.
	const bool atomicNeedsWorldEffects =
		(lightMask != 0u) || (gvk.im3dWaterDraw != 0) ||
		(wetRoadBaseBit != 0u) || (gvk.sunShadowsEnabled != 0) ||
		(carReflectionsActive() && (geometry->flags & Geometry::NORMALS) != 0);
	bool instanceSubmission=!skipMainPass && !DebugVisualization::MeshDebug() && gStaticInstancesEnabled &&
		!gvk.wristPanelOffscreen && !needsAuxCapture && !atomicNeedsWorldEffects;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(gvk.debugVizActive)instanceSubmission=false;
#endif
	if(!instanceSubmission && !skipMainPass)flushStaticInstances();
	const bool measureBindings = !skipMainPass && cacheBindings && gvk.frameTimestampEnabled && !instanceSubmission;
	const bool auditSampling = !skipMainPass && gStaticReuse.stats.sampled!=0;
	const bool foliageOwner=gClassicFoliageCutoutEnabled && gInstanceOwner.classicFoliage;
	const bool staticAtomic = (gOpaqueMeshBatchEnabled || auditSampling || instanceSubmission ||
	                           gStaticMeshCullEnabled || gStaticArrayBatchEnabled || foliageOwner) && cacheBindings &&
		OpaqueOrder::IsDefaultCallback(atomic->renderCB,Atomic::defaultRenderCB,gOpaqueOrderDefaultWrapper) &&
		geometry->numMorphTargets==1 && !geometry->lockedSinceInst &&
		atomic->getPipeline() && atomic->getPipeline()->platform==PLATFORM_VULKAN &&
		((ObjPipeline*)atomic->getPipeline())->instanceCB==defaultInstanceCB &&
		((ObjPipeline*)atomic->getPipeline())->renderCB==defaultRenderCB &&
		!(geometry->flags & Geometry::NATIVE) &&
		header->primType==VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	bool foliageCutout=!mirrorOnly && foliageOwner && staticAtomic && gvk.firstPersonActive && gvk.viewCount==2 &&
		!gvk.wristPanelOffscreen && !needsAuxCapture && !atomicNeedsWorldEffects &&
		!DebugVisualization::MeshDebug();
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	foliageCutout=foliageCutout && !gvk.debugVizActive;
#endif
	const bool batchAtomic = !DebugVisualization::MeshDebug() && gOpaqueMeshBatchEnabled && staticAtomic;
	const bool arrayAtomic=!mirrorOnly && gStaticArrayBatchEnabled && staticAtomic &&
		gInstanceOwner.entityClass==0 && gInstanceOwner.model>=0 &&
		gvk.firstPersonActive && gvk.viewCount==2 && !gvk.wristPanelOffscreen &&
		!needsAuxCapture && !atomicNeedsWorldEffects &&
		!DebugVisualization::MeshDebug()
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		&& !gvk.debugVizActive
#endif
		;
	// Drain before any unsupported writer can bind its own per-draw state
	// (especially the bone descriptor, which the merged pipeline also uses).
	if(!arrayAtomic && !skipMainPass) flushPendingCrossArray();
	std::optional<StaticMeshVisibility::Frusta> meshFrusta;
	if(!skipMainPass && gStaticMeshCullEnabled && staticAtomic && header->numMeshes>1 &&
	   gInstanceOwner.entityClass==0 && gInstanceOwner.model>=0 &&
	   gvk.firstPersonActive && gvk.stereoCullPlanesValid && gvk.viewCount==2 &&
	   !gvk.wristPanelOffscreen && !needsAuxCapture && !DebugVisualization::MeshDebug()
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	   && !gvk.debugVizActive
#endif
	){
		meshFrusta.emplace(gvk.stereoCullPlanes,push.model);
	}
	const bool measureBatch = !mirrorOnly && gOpaqueMeshBatchEnabled && gvk.frameTimestampEnabled;
	uint32 autoLodLevel = 0;
	if(gAutoLodEnabled && staticAtomic && !mirrorOnly &&
	   header->orderBoundsValid &&
	   (gInstanceOwner.entityClass == 0 || gInstanceOwner.entityClass == 3) &&
	   gInstanceOwner.model >= 0 &&
	   !DebugVisualization::MeshDebug()){
		const Sphere *worldBounds = atomic->getWorldBoundingSphere();
		if(worldBounds){
			const float dx = worldBounds->center.x - gvk.cameraWorldPos[0];
			const float dy = worldBounds->center.y - gvk.cameraWorldPos[1];
			const float dz = worldBounds->center.z - gvk.cameraWorldPos[2];
			const float distSq = dx * dx + dy * dy + dz * dz;
			if(gInstanceOwner.classicFoliage){
				if(header->totalNumIndex >= FoliageImpostor::kMinFoliageDecimateIndices &&
				   FoliageImpostor::ShouldUseFoliageDistanceLod(distSq, worldBounds->radius)){
					if(header->autoLodState == 0)
						ensureFoliageDistanceIndices(header);
					if(header->autoLodState == 1 && header->lodIbo != VK_NULL_HANDLE)
						autoLodLevel = 1;
				}
			}else if(header->totalNumIndex >= MeshOptimize::kAutoLodMinGeometryIndices &&
			         !isNamedLodModel(gInstanceOwner.name)){
				autoLodLevel = MeshOptimize::SelectAutoLodLevel(
					distSq, worldBounds->radius, false);
				if(autoLodLevel > 0 && header->autoLodState == 0)
					ensureAutoLodIndices(header);
				if(header->autoLodState != 1 || header->lodIbo == VK_NULL_HANDLE)
					autoLodLevel = 0;
			}
		}
	}
	const bool allowCrossArray = gCrossArrayBatchEnabled && instanceSubmission;
	bool bufferStatic=instanceSubmission && staticAtomic &&
		(gInstanceOwner.entityClass==0 || gInstanceOwner.entityClass==3) &&
		gInstanceOwner.model>=0;
	bool skippedUniqueInstance = false;
	bool repeatedGeometry = true;
	if(bufferStatic){
		if(header->lastInstanceFrame != gStaticInstanceFrameSerial){
			header->lastFrameDraws = (header->lastInstanceFrame + 1 == gStaticInstanceFrameSerial)
				? header->currentFrameDraws : 0;
			header->currentFrameDraws = 0;
			header->lastInstanceFrame = gStaticInstanceFrameSerial;
		}
		if(header->currentFrameDraws < 65535) ++header->currentFrameDraws;
		repeatedGeometry = header->lastFrameDraws > 1 || header->currentFrameDraws > 1;
		if(!repeatedGeometry && gInstanceCount == 0){
			instanceSubmission = false;
			bufferStatic = false;
			skippedUniqueInstance = true;
		}
	}
	StaticInstances::Bounds instanceBounds;
	bool instanceBoundsComputed = false;
	bool instanceBoundsValid = false;
	AtomicSubmission::Cache<VkPipeline,VkDescriptorSet,VkPipelineLayout>
		bindings(cacheBindings,measureBindings);
	const VkPipelineLayout layout = getPipelineLayout();
	VkDescriptorSet boundNeo[2]={};
	const VkDeviceSize vertexOffset = 0;
	const VkDeviceSize worldAttribOffset = shader == SHADER_WORLD ? header->vboAttribOffset : 0;
	bool legacyGeometryBound=false;
	// The collector or its immediate fallback binds these before the first draw.
	if(!skipMainPass && !arrayAtomic && (!instanceSubmission||!gStaticSubmissionCacheEnabled)){
		if(shader == SHADER_WORLD)
			bindCachedWorldVertexBuffers(commandBuffer, header->vbo, worldAttribOffset);
		else
			bindCachedVertexBuffer0(commandBuffer, header->vbo, vertexOffset);
		bindCachedIndexBuffer16(commandBuffer, header->ibo);
		legacyGeometryBound=true;
	}

	if(boneOffset != nil){
		VkDescriptorSet boneSet = getBoneDescriptor();
		vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        getPipelineLayout(), 2, 1, &boneSet,
		                        1, boneOffset);
	}

	// Opaque meshes first, blended meshes second. File order interleaves them,
	// and a blended triangle drawn before the opaque mesh behind it has only
	// the background to blend against -- the classic see-through-body artifact.
	// Vehicle alpha atomics frequently mix opaque bodywork and transparent side
	// glass.  Keep depth writes for the opaque pass, but do not let that glass
	// hide VR hands, held weapons and tracers rendered later in the frame.
	for(int32 blendPass = 0; blendPass < 2; blendPass++){
	InstanceData *inst = header->inst;
	for(uint32 i = 0; i < header->numMeshes; i++, inst++){
		Material *material = inst->material;
		// Glass shares atomics with opaque doors/bodywork. Preserve those
		// meshes and texture cutouts while hiding translucent glass materials.
		if(hideVehicleWindows && material && material->color.alpha < 255)
			continue;
		Raster *raster = material && material->texture ?
			material->texture->raster : nil;
		const bool textureAlpha = rasterHasAlpha(raster);

		const bool wantsBlend =
			inst->vertexAlpha || (material && material->color.alpha != 0xFF) ||
			textureAlpha;
		if(wantsBlend != (blendPass == 1))
			continue;

		if(material && material->texture){
			// A world texture that asks for plain LINEAR was authored when
			// nothing carried a mip chain. It has one now, generated or out
			// of the dictionary, and the sampler holds a LINEAR request at
			// level zero -- which is why a leaf mask is sampled at full
			// resolution from any distance and sparkles. The interface keeps
			// that clamp: fonts and the radar draw through Im2D, not here.
			// Only for a chain this backend built. Those are filtered with
			// the colour weighted by alpha; the ones baked into the model
			// packs are not, so their levels carry a dark rim around every
			// shape in the mask and reading them turns foliage and neon into
			// a lattice. Lift this once the packs are rebuilt with the fixed
			// txdcompress.
			uint32 textureFilter = material->texture->getFilter();
			if(textureFilter == Texture::LINEAR && raster != nil &&
			   rasterNumLevels(raster) > 1 &&
			   (!textureAlpha || rasterHasGeneratedMips(raster)))
				textureFilter = Texture::LINEARMIPLINEAR;
			SetRenderState(TEXTUREFILTER, textureFilter);
			SetRenderState(TEXTUREADDRESSU, material->texture->getAddressU());
			SetRenderState(TEXTUREADDRESSV, material->texture->getAddressV());
		}
		SetRenderState(VERTEXALPHA,
			inst->vertexAlpha ||
			(material && material->color.alpha != 0xFF) ||
			textureAlpha ? 1 : 0);

		const uint32 savedZWrite = gstate.zWriteEnabled;
		// The PS2 alpha rule, which reVC asks for and this backend used to
		// ignore. A blended mesh that writes depth goes twice: the solid
		// half claims the depth buffer, the faint half only blends. Without
		// it the invisible border around a masked element writes depth for
		// colour it never contributes, and whatever stands behind it is cut
		// away -- a railing carving its own outline out of a wall.
		// The class both rules act on: a blended mesh that writes depth
		// and is not a vehicle -- masked world geometry, which the game
		// marks by asking for the PS2 rule in the first place.
		const bool masked = gstate.gsAlphaTest != 0 && wantsBlend &&
			savedZWrite != 0 && !vehicleAlphaPass;
		// Alpha to coverage was tried here and taken out again: it turns
		// the mask into per-sample coverage, and at two or four samples
		// that is a dither pattern, not a soft edge. On a neon tube or a
		// leaf it reads as a lattice. Multisampling still earns its place
		// on the geometry it was made for -- railings, poles, wires.
		const bool vehicleSplit = splitVehicleAlpha(vehicleAlphaPass != 0, wantsBlend, savedZWrite != 0);
		const bool gsSplit = vehicleSplit || (masked && getPs2AlphaTestEnabled());
		const float splitReference = vehicleSplit ? vehicleOpaqueReference() : gstate.gsAlphaTestRef/255.0f;
		// Leaf masks are the highest frequency in the game and the thing
		// that sparkles at distance. Nothing spatial can resolve detail
		// finer than a pixel, so the honest answer is to stop asking for
		// it: bias the mask down the mip chain and let it soften, which is
		// what a temporal filter does for this on desktop.
		//
		// Keyed off the whole blended mask class, not the depth-writing
		// half of it. Foliage comes through the alpha list, which draws
		// back to front with depth writes off, so it never was in the
		// class the PS2 rule carved out -- the fences and the neon were,
		// which is why they answered and the leaves did not.
		const bool blendedMask = wantsBlend && !vehicleAlphaPass &&
			gstate.alphaTestFunction != ALPHAALWAYS;
		gstate.mipLodBias = blendedMask ? getMaskedMipBias() : 0;
		// Later meshes can inherit sampler state. Update it even when this
		// range can be rejected before pipeline and descriptor resolution.
		if(meshFrusta && (!material || !MatFX::get(material)) &&
		   !meshFrusta->Visible(inst->visibilityBounds)){
			if(gvk.sunShadowsEnabled && !mirrorOnly && shader == SHADER_WORLD &&
			   boneOffset == nil && !wantsBlend && !masked &&
			   (gInstanceOwner.entityClass != 0 || gInstanceOwner.classicFoliage ||
			    gvk.sunBuildingShadowsEnabled != 0)){
				const bool32 isBuilding = (gInstanceOwner.entityClass == 0 && !gInstanceOwner.classicFoliage) ? 1 : 0;
				recordSunShadowCaster(header->vbo, header->ibo, inst->numIndex,
				                      inst->offset / 2, push.model, isBuilding);
			}
			continue;
		}
		uint32 uploadedPasses=UniformAlphaPolicy::Both;
		uint32 alphaPasses=selectAtomicAlphaPasses(inst,material,raster,geometry,
			shader,boneOffset,gsSplit,vehicleSplit,textureAlpha,splitReference,&uploadedPasses);
		const bool opaqueWorldPipeline=useOpaqueWorldPipeline(inst,material,raster,
			geometry,shader,boneOffset,gsSplit,wantsBlend,textureAlpha);
		// Sampler/raster state is identical across this mesh's split halves.
		// Resolve lazily, after a pipeline succeeds, and never reuse over a mesh.
		VkDescriptorSet textureSet = VK_NULL_HANDLE;
		bool textureResolved = false;
		if(uploadedPasses!=UniformAlphaPolicy::Both){
			// If the descriptor falls back to white, use the baseline proof.
			// Low texture alpha is only relevant when this raster is bound.
			textureSet=getTextureDescriptor(raster);
			textureResolved=true;
			bindings.TextureLookup();
			if(!isFallbackTextureDescriptor(textureSet)){
				alphaPasses=uploadedPasses;
				if(uploadedPasses==UniformAlphaPolicy::Solid)
					++gAlphaBoundStats.uploadedFaintSkipped;
				else{
					++gAlphaBoundStats.uploadedSolidSkipped;
					++gAlphaBoundStats.solidPassesSkipped;
				}
				gAlphaBoundStats.indicesSkipped+=inst->numIndex;
			}
		}
		// Keep the original depth-writing half and its alpha test. This
		// opt-in tradeoff drops only the soft edge on selected foliage.
		if(foliageCutout && masked && gsSplit && alphaPasses==UniformAlphaPolicy::Both &&
		   textureAlpha && material && material->color.alpha==255 && !inst->vertexAlpha &&
		   !MatFX::get(material) && gstate.alphaTestFunction!=ALPHAALWAYS &&
		   gstate.zTestEnabled && gstate.srcBlend==BLENDSRCALPHA && gstate.dstBlend==BLENDINVSRCALPHA &&
		   splitReference>UniformAlphaPolicy::Margin && splitReference<1-UniformAlphaPolicy::Margin){
			alphaPasses=UniformAlphaPolicy::Solid;
			++gAlphaBoundStats.foliageFaintSkipped;
		}
		const int firstGsPass=(alphaPasses&UniformAlphaPolicy::Solid)?0:1;
		bool emittedEdges=false;
		for(int gsPass = 0; gsPass < (gsSplit ? 2 : 1); gsPass++){
		// Skip before state changes/binds: the complementary shader test is
		// guaranteed to discard every fragment, including motion outputs.
		if(!(alphaPasses&(1u<<gsPass)))continue;
		if((vehicleAlphaPass && wantsBlend && !vehicleSplit) || (gsSplit && gsPass == 1))
			gstate.zWriteEnabled = 0;
		const uint32 savedAlphaFunction = gstate.alphaTestFunction;
		if(vehicleSplit) gstate.alphaTestFunction = ALPHAGREATEREQUAL;
		else if(opaqueWorldPipeline) gstate.alphaTestFunction = ALPHAALWAYS;
		const bool profileDepthWrite = gstate.zWriteEnabled != 0;
		const bool profileAlphaTest = gstate.alphaTestFunction != ALPHAALWAYS;
        const uint32 savedCull=gstate.cullMode;
        bool backfaceMesh=false;
        if(gWorldBackfaceEnabled){
            ++gWorldBackfaceStats.candidates;
            const int32 matFxEffects=material?MatFX::getEffects(material):MatFX::NOTHING;
            backfaceMesh=backfaceAtomic && savedCull==CULLNONE && !wantsBlend && !gsSplit &&
                !inst->vertexAlpha && !textureAlpha && material && material->color.alpha==255 &&
                gstate.zTestEnabled && profileDepthWrite && !gstate.vertexAlphaEnabled &&
                (matFxEffects==MatFX::NOTHING || matFxEffects==MatFX::DUAL);
            if(backfaceMesh)gstate.cullMode=CULLBACK;
            else ++gWorldBackfaceStats.rejectState;
        }
		// Bindless Multi-Draw Indirect fast path for static opaque world meshes
		// (supports both Classic PC and Original Xbox MatFX::DUAL lightmapped buildings
		// with arbitrary texture sizes and zero per-draw descriptor binds).
		const bool bindlessCandidate = getBindlessWorldEnabled() && isBindlessWorldReady() && !mirrorOnly &&
			staticAtomic && gInstanceOwner.entityClass == 0 && gInstanceOwner.model >= 0 &&
			gInstanceOwner.flags == 0 && gvk.firstPersonActive && !gvk.wristPanelOffscreen &&
			!needsAuxCapture && !atomicNeedsWorldEffects && !DebugVisualization::MeshDebug() &&
			!wantsBlend && !gsSplit && profileDepthWrite && gstate.zTestEnabled &&
			!profileAlphaTest && !gstate.vertexAlphaEnabled &&
			material != nil && inst->numIndex > 0 && (inst->numIndex % 3) == 0 &&
			(inst->offset % 2) == 0 &&
			isfinite(material->surfaceProps.ambient) && isfinite(material->surfaceProps.diffuse)
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
			&& !gvk.debugVizActive
#endif
			;
		if(bindlessCandidate){
			MatFX *blFx = MatFX::get(material);
			const int32 blFxType = blFx ? blFx->getEffects(material) : MatFX::NOTHING;
			const bool hasGloss = gvk.neoEnabled && material->texture &&
				findNeoGlossRaster(material->texture) != nil;
			const bool hasDual = gvk.neoEnabled && blFx && geometry->numTexCoordSets > 1 &&
				blFxType == MatFX::DUAL;
			if(!hasGloss && (blFx == nil || hasDual)){
				uint32 dualSlot = 0;
				bool dualOk = true;
				if(hasDual){
					Texture *dualTex = blFx->getDualTexture();
					if(dualTex && dualTex->raster){
						dualSlot = getBindlessTextureSlot(dualTex->raster, dualTex->getFilter(),
						                                  dualTex->getAddressU(), dualTex->getAddressV());
						if(dualSlot == BindlessSlotAllocator::kFallbackSlot)
							dualOk = false;
					}
				}
				const uint32 baseSlot = raster ?
					getBindlessTextureSlot(raster, gstate.textureFilter,
					                       gstate.textureAddressU, gstate.textureAddressV) :
					BindlessSlotAllocator::kFallbackSlot;
				const bool baseOk = (raster == nil) || (baseSlot != BindlessSlotAllocator::kFallbackSlot);
				if(baseOk && dualOk){
					if(const BindlessMegaGeom *mega = ensureBindlessMegaGeometry(header)){
						if(gBindlessQueue[0].size() + gBindlessQueue[1].size() >= kBindlessMaxDrawsPerFrame){
							flushBindlessWorldDraws();
							bindings.Invalidate();
							legacyGeometryBound = false;
						}
						if(gInstanceCount > 0 || crossArrayDrawCount > 0){
							flushStaticInstances();
							bindings.Invalidate();
							legacyGeometryBound = false;
						}
						QueuedBindlessDraw q = {};
						memcpy(q.data.model, push.model, sizeof(q.data.model));
						const bool modulate = (geometry->flags & Geometry::MODULATE) != 0;
						q.data.materialColour[0] = modulate ? material->color.red / 255.0f : 1.0f;
						q.data.materialColour[1] = modulate ? material->color.green / 255.0f : 1.0f;
						q.data.materialColour[2] = modulate ? material->color.blue / 255.0f : 1.0f;
						q.data.materialColour[3] = 1.0f;
						memcpy(q.data.ambientLight, push.ambientLight, sizeof(q.data.ambientLight));
						memcpy(q.data.lightDirColour, push.lightDirColour, sizeof(q.data.lightDirColour));
						q.data.surfaceProps[0] = material->surfaceProps.ambient;
						q.data.surfaceProps[1] = material->surfaceProps.diffuse;
						q.data.baseTexSlot = baseSlot;
						q.data.dualTexSlot = dualSlot;
						q.cmd.indexCount = inst->numIndex;
						q.cmd.instanceCount = 1;
						q.cmd.firstIndex = mega->firstIndex + (inst->offset / 2);
						q.cmd.vertexOffset = (int32)mega->firstVertex;
						q.cmd.firstInstance = 0;
						q.profileFlags = DrawProfile::WritesDepth;
						q.owner = gInstanceOwner;
						gBindlessQueue[backfaceMesh ? 1 : 0].push_back(q);
						if(backfaceMesh){
							++gWorldBackfaceStats.draws;
							gWorldBackfaceStats.indices += inst->numIndex;
						}
						gstate.cullMode = savedCull;
						gstate.zWriteEnabled = savedZWrite;
						gstate.alphaTestFunction = savedAlphaFunction;
						continue;
					}
				}
			}
		}
		if(!mirrorOnly && flushBindlessWorldDraws()){
			bindings.Invalidate();
			legacyGeometryBound = false;
		}
		if(arrayAtomic && !wantsBlend && !gsSplit && profileDepthWrite &&
		   gstate.zTestEnabled && !profileAlphaTest){
			PushConstants arrayPush={};
			memcpy(arrayPush.model,push.model,sizeof(push.model));
			memcpy(arrayPush.ambientLight,push.ambientLight,sizeof(push.ambientLight));
			memcpy(arrayPush.lightDirColour,push.lightDirColour,sizeof(push.lightDirColour));
			unsigned merged=0;
			try {
				merged=drawStaticArrayBatch(atomic,geometry,header,i,arrayPush,meshFrusta?&*meshFrusta:nullptr,
				                           allowCrossArray);
				if(!merged && gvk.neoEnabled)
					merged=drawStaticArrayDualBatch(geometry,header,i,arrayPush,meshFrusta?&*meshFrusta:nullptr);
			} catch(const std::bad_alloc &) {
				gStaticArrayStats.Fallback(StaticArrayBatch::Result::HostAllocation);
			}
			if(merged){
				if(backfaceMesh){
					++gWorldBackfaceStats.draws;
					for(unsigned k=0;k<merged;++k)
						gWorldBackfaceStats.indices+=header->inst[i+k].numIndex;
				}
				gstate.cullMode=savedCull;
				gstate.zWriteEnabled=savedZWrite;
				gstate.alphaTestFunction=savedAlphaFunction;
				// The next ordinary draw must see its own geometry and texture.
				bindings.Invalidate();
				boundNeo[0]=boundNeo[1]=VK_NULL_HANDLE;
				legacyGeometryBound=false;
				i+=merged-1;
				inst+=merged-1;
				continue;
			}
		}
		if(!mirrorOnly && flushPendingCrossArray()){
			bindings.Invalidate();
			legacyGeometryBound=false;
		}
		VkDescriptorSet neoSets[2]={};
		uint32 neoFlags=0;
		Raster *neoLightmap=nil,*neoGloss=nil;
		if(gvk.neoEnabled){
			MatFX *fx=material?MatFX::get(material):nil;
			if(fx && geometry->numTexCoordSets>1 && fx->getEffects(material)==MatFX::DUAL){
				auto tex=fx->getDualTexture();if(tex && tex->raster){neoLightmap=tex->raster;neoFlags|=2;}
			}
			if(material && material->texture){
				Raster *cachedGloss=findNeoGlossRaster(material->texture);
				if(cachedGloss){neoGloss=cachedGloss;neoFlags|=4;}
			}
			if(fx && fx->getEffectIndex(MatFX::ENVMAP)>=0 && (geometry->flags&Geometry::NORMALS) &&
			   !gvk.im3dWaterDraw){
				neoFlags|=8;
				const float32 spec=fminf(fmaxf(material->surfaceProps.specular,0.0f),1.0f);
				neoFlags|=uint32(spec*63.0f+0.5f)<<5;
				if(gvk.neoCarReflectionMask)neoGloss=gvk.neoCarReflectionMask;
			}
			if(gPedestrianRim.Eligible(shader==SHADER_SKIN,
			    (geometry->flags&Geometry::LIGHT)!=0,
			    (geometry->flags&Geometry::NORMALS)!=0)) neoFlags|=16;
		}
		// Only select the Neo fragment pipeline (and bind sets 4-5) when this draw
		// actually consumes lightmap (2), road gloss (4), or vehicle specular (8).
		// Rim lighting (16) is vertex-only and uses the normal stripped fragment shader.
		const bool drawNeedsNeoFragment = gvk.neoEnabled && (neoFlags & 14u) != 0u;
		const bool32 savedNeoEnabled = gvk.neoEnabled;
		gvk.neoEnabled = drawNeedsNeoFragment ? 1 : 0;
		VkPipeline pipeline = getPipeline(shader,
		                                  (VkPrimitiveTopology)header->primType);
		const bool opaqueDraw = !wantsBlend && !gsSplit && gstate.zTestEnabled &&
			!gstate.vertexAlphaEnabled && profileDepthWrite && !profileAlphaTest;
		const bool cutoutDraw = foliageCutout && !drawNeedsNeoFragment && masked && gsSplit && gsPass == 0 &&
			alphaPasses == UniformAlphaPolicy::Solid && textureAlpha &&
			header->numMeshes == 1 && header->totalNumIndex <= 512 &&
			material && material->color.alpha == 255 && !inst->vertexAlpha &&
			!MatFX::get(material) && gstate.zTestEnabled && profileDepthWrite &&
			profileAlphaTest && gstate.vertexAlphaEnabled &&
			gstate.srcBlend == BLENDSRCALPHA && gstate.dstBlend == BLENDINVSRCALPHA;
		VkPipeline instancePipeline=VK_NULL_HANDLE;
		if(bufferStatic && !drawNeedsNeoFragment && repeatedGeometry && (opaqueDraw || cutoutDraw)){
			instancePipeline=getPipeline(SHADER_WORLD_INSTANCED,(VkPrimitiveTopology)header->primType);
			if(!instancePipeline)++gStaticInstanceStats.pipelineMiss;
		}
		gvk.neoEnabled = savedNeoEnabled;
        gstate.cullMode=savedCull;
		gstate.zWriteEnabled = savedZWrite;
		gstate.alphaTestFunction = savedAlphaFunction;
		if(pipeline == VK_NULL_HANDLE)
			continue;
		if(!skipMainPass && !instanceSubmission && !legacyGeometryBound){
			if(shader == SHADER_WORLD)
				bindCachedWorldVertexBuffers(commandBuffer, header->vbo, worldAttribOffset);
			else
				bindCachedVertexBuffer0(commandBuffer, header->vbo, vertexOffset);
			bindCachedIndexBuffer16(commandBuffer, header->ibo);
			legacyGeometryBound=true;
		}
		if(!skipMainPass && !instanceSubmission && bindings.PipelineBind(pipeline))
			bindCachedPipeline(commandBuffer, pipeline);
		if(!cacheBindings || !textureResolved){
			textureSet = getTextureDescriptor(raster);
			textureResolved = true;
			bindings.TextureLookup();
		}
		if(!skipMainPass && !instanceSubmission && bindings.TextureBind(layout,textureSet))
			bindCachedTextureSet(commandBuffer, layout, textureSet);

		if(drawNeedsNeoFragment){
			neoSets[0]=getTextureDescriptor(neoLightmap);neoSets[1]=getTextureDescriptor(neoGloss);
			if(!skipMainPass && (neoSets[0]!=boundNeo[0] || neoSets[1]!=boundNeo[1])){
				vkCmdBindDescriptorSets(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,4,2,neoSets,0,nil);
				boundNeo[0]=neoSets[0];boundNeo[1]=neoSets[1];
			}
		}
		push.ambientLight[3]=(gstate.fogEnabled?1.0f:0.0f)+float32(neoFlags);
		if(material && (geometry->flags & Geometry::MODULATE)){
			push.materialColour[0] = material->color.red / 255.0f;
			push.materialColour[1] = material->color.green / 255.0f;
			push.materialColour[2] = material->color.blue / 255.0f;
			push.materialColour[3] = material->color.alpha / 255.0f;
			push.surfaceProps[0] = material->surfaceProps.ambient;
			push.surfaceProps[1] = material->surfaceProps.diffuse;
		}else if(material){
			// No MODULATE flag: the material colour is ignored, exactly as
			// gl3's setMaterial substitutes white. Surface properties still
			// apply -- they scale the lighting, not the colour.
			push.materialColour[0] = push.materialColour[1] =
			push.materialColour[2] = push.materialColour[3] = 1.0f;
			push.surfaceProps[0] = material->surfaceProps.ambient;
			push.surfaceProps[1] = material->surfaceProps.diffuse;
		}else{
			push.materialColour[0] = push.materialColour[1] =
			push.materialColour[2] = push.materialColour[3] = 1.0f;
			push.surfaceProps[0] = 1.0f;
			push.surfaceProps[1] = 1.0f;
		}
		if(neoFlags&2) push.materialColour[0]=push.materialColour[1]=push.materialColour[2]=1.0f;
		// The specular coefficient never reached the shaders, so the slot
		// carries the dynamic-light state for this draw instead, packed as an
		// exact small integer: bits 0-7 the surface light mask, bits 8-15 the
		// glow mask, bit 16 whether the mesh brought real normals -- the
		// per-pixel lights pick between the vertex normal and a facet normal
		// from derivatives with that one -- bits 17-22 the material's MatFX
		// env coefficient for the reflection, quantised to 6 bits, and
		// bit 23 the occupied vehicle, which keeps the panorama layer only.
		uint32 envBits = 0;
		if(carReflectionsActive() && material != nil &&
		   (geometry->flags & Geometry::NORMALS)){
			MatFX *matfx = MatFX::get(material);
			if(matfx != nil){
				const int32 slot = matfx->getEffectIndex(MatFX::ENVMAP);
				if(slot >= 0){
					// The game quarters every coefficient "for PC"
					// (SetDefaultEnvironmentMapCB); the PS2 build kept them
					// as authored, and so does this path.
					float32 coefficient =
						matfx->fx[slot].env.coefficient*4.0f;
					if(coefficient > 1.0f) coefficient = 1.0f;
					if(coefficient > 0.0f)
						envBits = (uint32)(coefficient*63.0f + 0.5f);
					Texture *envTex = matfx->fx[slot].env.tex;
					if(envTex != nil && envTex->raster != nil)
						gvk.envRaster = envTex->raster;
				}
			}
		}
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		// The visualizer replaces the packed mask with a bare colour index.
		// Both paths bit-cast uint32 into surfaceProps[2] so all 32 bits
		// survive without IEEE-754 24-bit significand rounding.
		if(gvk.debugVizActive){
			const uint32 tintBits = gvk.debugTint;
			memcpy(&push.surfaceProps[2], &tintBits, sizeof(tintBits));
		}else
#endif
		{
			const uint32 wetRoadBit =
				(wetRoadBaseBit != 0u && !wantsBlend && material != nil &&
				 material->color.alpha == 255 &&
				 isWetRoadEligibleTexture(material->texture)) ?
				wetRoadBaseBit : 0u;
			const uint32 surfaceBits = lightMask |
				((geometry->flags & Geometry::NORMALS) ? 0x10000u : 0u) |
				(envBits << 17) | ownVehicleBit | waterBit | wetRoadBit;
			memcpy(&push.surfaceProps[2], &surfaceBits, sizeof(surfaceBits));
		}
		push.surfaceProps[3] = gsSplit ?
			(gsPass == 0 ? splitReference : -splitReference) :
			gstate.alphaTestRef/255.0f;


		// Never defer commands across objects or reorder geometry. Compatible
		// adjacent index ranges share every per-atomic value and the exact
		// texture/sampler and material state used to build this push block.
		uint32 batchMeshes=1,drawIndices=inst->numIndex;
		VkBuffer drawIbo = header->ibo;
		uint32 drawFirstIndex = inst->offset / 2;
		bool usingAutoLod = false;
		if(autoLodLevel > 0 && header->lodIbo != VK_NULL_HANDLE){
			const uint32 lodNum = (autoLodLevel == 2 && inst->lod2NumIndex > 0) ?
				inst->lod2NumIndex : inst->lod1NumIndex;
			const uint32 lodOff = (autoLodLevel == 2 && inst->lod2NumIndex > 0) ?
				inst->lod2Offset : inst->lod1Offset;
			if(lodNum > 0 && lodNum < inst->numIndex){
				drawIbo = header->lodIbo;
				drawFirstIndex = lodOff / 2;
				drawIndices = lodNum;
				usingAutoLod = true;
			}
		}
		const bool batchState = !usingAutoLod && batchAtomic && !wantsBlend && !gsSplit &&
			!inst->vertexAlpha && !textureAlpha && profileDepthWrite &&
			gstate.zTestEnabled && !profileAlphaTest && !gvk.im3dWaterDraw &&
			sameOpaqueBatchMaterialOrDual(material,material);
		if(measureBatch){
			if(batchState) ++gOpaqueMeshBatchStats.eligible;
			else ++gOpaqueMeshBatchStats.rejectedState;
		}
		if(batchState){
			while(i+batchMeshes<header->numMeshes && batchMeshes<OpaqueMeshBatch::MaxMeshes){
				const InstanceData &next=inst[batchMeshes];
				if(meshFrusta && !meshFrusta->Visible(next.visibilityBounds))
					break;
				if(measureBatch) ++gOpaqueMeshBatchStats.checks;
				if(next.vertexAlpha || !sameOpaqueBatchMaterialOrDual(material,next.material)){
					if(measureBatch) ++gOpaqueMeshBatchStats.rejectedMaterial;
					break;
				}
				if(!OpaqueMeshBatch::CanAppend(inst->offset,drawIndices,next.offset,next.numIndex,batchMeshes)){
					if(measureBatch) ++gOpaqueMeshBatchStats.rejectedRange;
					break;
				}
				drawIndices+=next.numIndex;
				++batchMeshes;
			}
		}
		if(measureBatch && batchMeshes>1){
			gOpaqueMeshBatchStats.merged+=batchMeshes;
			gOpaqueMeshBatchStats.savedDraws+=batchMeshes-1;
		}
		// Sampled feasibility audit only: ignore transform in the grouping key,
		// but require exact geometry range, pipeline, descriptor and lighting.
		// No GPU command/state is changed by this measurement.
		if(auditSampling){
			const auto auditStart=std::chrono::steady_clock::now();
			const auto &recording=gvk.frames[gvk.activeFrame].gpuProfile;
			const auto &owner=recording.geometry.entity;
			const bool worldPhase=recording.active==GpuPassProfile::Roads ||
				recording.active==GpuPassProfile::World || recording.active==GpuPassProfile::Fading;
			if(owner.entityClass!=0 || owner.model<0)
				++gStaticReuse.stats.rejectedOwner;
			else if(!staticAtomic || !worldPhase || gvk.wristPanelOffscreen ||
				wantsBlend || gsSplit || inst->vertexAlpha || textureAlpha ||
				!profileDepthWrite || !gstate.zTestEnabled || profileAlphaTest ||
				gvk.im3dWaterDraw || !sameOpaqueBatchMaterial(material,material))
				++gStaticReuse.stats.rejectedState;
			else{
				bool finite=true;
				for(float value:push.model)if(!isfinite(value))finite=false;
				if(!finite)++gStaticReuse.stats.rejectedTransform;
				else{
					StaticReuseAudit::Key key;
					key.geometry=(uint64)(uintptr_t)header;
					key.pipeline=(uint64)(uintptr_t)pipeline;
					key.texture=(uint64)(uintptr_t)textureSet;
					key.first=inst->offset/2;key.count=drawIndices;key.model=owner.model;
					static_assert(sizeof(PushConstants)==128,"Audit non-transform push layout");
					memcpy(key.state,push.materialColour,sizeof(key.state));
					const float position[3]={ltm->pos.x,ltm->pos.y,ltm->pos.z};
					gStaticReuse.Observe(key,(uint64)(uintptr_t)atomic,position);
				}
			}
			gStaticReuse.stats.cpuMs+=std::chrono::duration<double,std::milli>(
				std::chrono::steady_clock::now()-auditStart).count();
		}
        if(backfaceMesh){++gWorldBackfaceStats.draws;gWorldBackfaceStats.indices+=drawIndices;}
		const uint32 profileFlags=(gsPass==firstGsPass?DrawProfile::Mesh:DrawProfile::Extra) |
            (wantsBlend?DrawProfile::HasAlpha:0) |
            (textureAlpha?DrawProfile::HasTextureAlpha:0) |
            (inst->vertexAlpha?DrawProfile::HasVertexAlpha:0) |
            (material&&material->color.alpha!=255?DrawProfile::HasMaterialAlpha:0) |
            (profileAlphaTest?DrawProfile::HasAlphaTest:0) |
            (profileDepthWrite?DrawProfile::WritesDepth:0) |
            (gsSplit&&!vehicleSplit?DrawProfile::Ps2:0) |
            (vehicleSplit?DrawProfile::Vehicle:0) |
            (boneOffset?DrawProfile::Skin:0);
		const bool allowShadowCast = shadowOnly ||
			gInstanceOwner.entityClass != 0 ||
			gInstanceOwner.classicFoliage ||
			gvk.sunBuildingShadowsEnabled != 0;
		if(gvk.sunShadowsEnabled && !mirrorOnly && allowShadowCast){
			const bool shadowOpaque = opaqueDraw ||
				(vehicleSplit && gsPass == 0) ||
				(!wantsBlend && !gsSplit && gstate.zTestEnabled && profileDepthWrite && !masked);
			const bool shadowCutout = cutoutDraw ||
				(masked && gsSplit && gsPass == 0 && textureSet != VK_NULL_HANDLE);
			if(shader == SHADER_WORLD && boneOffset == nil){
				if(shadowOpaque){
					const bool32 isBuilding = (gInstanceOwner.entityClass == 0 && !gInstanceOwner.classicFoliage) ? 1 : 0;
					recordSunShadowCaster(header->vbo, drawIbo, drawIndices,
					                      drawFirstIndex, push.model, isBuilding);
				}else if(shadowCutout && textureSet != VK_NULL_HANDLE){
					const float32 aRef = fabsf(push.surfaceProps[3]) > 0.01f
						? fabsf(push.surfaceProps[3]) : 0.35f;
					recordSunShadowCasterCutout(header->vbo, worldAttribOffset,
					                            drawIbo, drawIndices, drawFirstIndex,
					                            push.model, textureSet, aRef);
				}
			}else if(shader == SHADER_SKIN && boneOffset != nil && (shadowOpaque || shadowCutout)){
				recordSunShadowCasterSkinned(header->vbo, drawIbo, drawIndices,
				                             drawFirstIndex, push.model, *boneOffset);
			}
		}
		if(shadowOnly){
			i += batchMeshes - 1;
			inst += batchMeshes - 1;
			continue;
		}
		const bool instanceEligible = opaqueDraw || cutoutDraw;
		const bool bufferDraw=bufferStatic && !drawNeedsNeoFragment && material && !MatFX::get(material) &&
			drawIndices && drawIndices%3==0 && isfinite(material->surfaceProps.ambient) &&
			isfinite(material->surfaceProps.diffuse);
		if(mirrorOnly){
			capturePhysicalScopeDraw(pipeline, textureSet, push, header->vbo, 0,
				drawIbo, 0, drawIndices, drawFirstIndex, boneOffset, atomic, neoSets,
				worldAttribOffset);
			i += batchMeshes - 1;
			inst += batchMeshes - 1;
			continue;
		}
		if(gStaticInstancesEnabled && !instanceSubmission && !skippedUniqueInstance)++gStaticInstanceStats.rejectState;
		if(instanceSubmission){
			bool queuedDraw = false;
			if(bufferDraw && (instanceEligible || gInstanceCount > 0)){
				if(!instanceBoundsComputed){
					instanceBounds = staticInstanceBounds(header, push);
					instanceBoundsValid = StaticInstances::FiniteBounds(instanceBounds);
					instanceBoundsComputed = true;
					if(!instanceBoundsValid){
						++gStaticInstanceStats.rejectBounds;
						bufferStatic = false;
					}
				}
				if(instanceBoundsValid){
					if(gInstanceCount == StaticInstances::Window){
						flushStaticInstances();
						bindings.Invalidate();
						legacyGeometryBound = false;
					}
					if(instanceEligible || gInstanceCount > 0){
						StaticInstanceDraw &d=gInstanceDraws[gInstanceCount++];
						d.pipeline=pipeline;d.instanced=instancePipeline;d.texture=textureSet;
						d.vertices=header->vbo;d.attribOffset=worldAttribOffset;d.indices=drawIbo;d.first=drawFirstIndex;d.count=drawIndices;
						d.flags=profileFlags;d.push=push;d.owner=gInstanceOwner;d.object=(uint64)(uintptr_t)atomic;
						d.position[0]=ltm->pos.x;d.position[1]=ltm->pos.y;d.position[2]=ltm->pos.z;d.bounds=instanceBounds;
						d.opaque=opaqueDraw;d.cutout=cutoutDraw;
						++gStaticInstanceStats.queued;gStaticInstanceStats.sourceIndices+=drawIndices;
						queuedDraw = true;
					}
				}else{
					++gStaticInstanceStats.rejectState;
					if(gInstanceCount > 0){
						flushStaticInstances();
						bindings.Invalidate();
						legacyGeometryBound = false;
					}
				}
			}else if(!bufferDraw){
				++gStaticInstanceStats.rejectState;
				if(gInstanceCount > 0){
					flushStaticInstances();
					bindings.Invalidate();
					legacyGeometryBound = false;
				}
			}
			if(queuedDraw){
				i+=batchMeshes-1;inst+=batchMeshes-1;continue;
			}
			// A flush may have changed every graphics binding. Restore this
			// draw cleanly; bone set 2 is untouched by the instanced emitter.
			if(!legacyGeometryBound){
				if(shader == SHADER_WORLD)
					bindCachedWorldVertexBuffers(commandBuffer, header->vbo, worldAttribOffset);
				else
					bindCachedVertexBuffer0(commandBuffer, header->vbo, vertexOffset);
				bindCachedIndexBuffer16(commandBuffer, drawIbo);
				legacyGeometryBound = true;
			}
			if(bindings.PipelineBind(pipeline))
				bindCachedPipeline(commandBuffer, pipeline);
			if(bindings.TextureBind(layout, textureSet))
				bindCachedTextureSet(commandBuffer, layout, textureSet);
		}
		if(usingAutoLod || gvk.bindCacheIbo != drawIbo)
			bindCachedIndexBuffer16(commandBuffer, drawIbo);
		vkCmdPushConstants(commandBuffer, getPipelineLayout(),
		                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
		                   0, sizeof(push), &push);

		if(needsAuxCapture){
			const bool32 auxiliaryOnly = capturePhysicalScopeDraw(pipeline, textureSet, push, header->vbo, 0,
				drawIbo, 0, drawIndices, drawFirstIndex, boneOffset, atomic, neoSets,
				worldAttribOffset);
			if(auxiliaryOnly){
				i += batchMeshes - 1;
				inst += batchMeshes - 1;
				continue;
			}
		}
        if(DebugVisualization::Get().mesh != DebugVisualization::Wire || DebugVisualization::IsOverdraw()){
            countGpuProfileDraw(drawIndices, header->primType,profileFlags);
            vkCmdDrawIndexed(commandBuffer, drawIndices, 1, drawFirstIndex, 0, 0);
        }
        if(!emittedEdges && DebugVisualization::Get().mesh != DebugVisualization::Solid && !DebugVisualization::IsOverdraw()){
            DrawDebugEdges(commandBuffer,header,inst,shader,push,textureSet,boneOffset,neoSets,profileFlags);
            emittedEdges=true;
            vkCmdBindPipeline(commandBuffer,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        }
		i+=batchMeshes-1;
		inst+=batchMeshes-1;
		}
	}
	}
	if(measureBindings) gAtomicSubmissionStats.Add(bindings.stats);
}

namespace {

struct AutoLodMeshRange {
	uint32 offset;
	uint32 numIndex;
};

struct AutoLodJob {
	InstanceDataHeader *header = nullptr;
	bool foliageMode = false;
	float diagSq = 0.0f;
	uint32 vertexCount = 0;
	std::vector<float> positions; // tightly packed xyz (3 floats/vert)
	std::vector<float> uvs;       // tightly packed uv (2 floats/vert)
	std::vector<uint16> indices;
	std::vector<AutoLodMeshRange> meshes;
};

struct AutoLodMeshResult {
	uint32 lod1Offset = 0;
	uint32 lod1NumIndex = 0;
	uint32 lod2Offset = 0;
	uint32 lod2NumIndex = 0;
};

struct AutoLodResult {
	InstanceDataHeader *header = nullptr;
	std::vector<uint16> lodIndices;
	std::vector<AutoLodMeshResult> meshResults;
};

struct AutoLodPool {
	std::mutex mutex;
	std::condition_variable cv;
	std::deque<AutoLodJob> jobs;
	std::deque<AutoLodResult> results;
	std::unordered_set<const InstanceDataHeader *> liveHeaders;
	std::vector<std::thread> workers;
	bool running = false;
	bool stopping = false;

	void ensureStartedLocked()
	{
		if(running) return;
		stopping = false;
		running = true;
		const int count = 2;
		workers.reserve(count);
		for(int i = 0; i < count; ++i)
			workers.emplace_back(&AutoLodPool::workerMain, this);
	}

	void workerMain()
	{
		for(;;){
			AutoLodJob job;
			{
				std::unique_lock<std::mutex> lock(mutex);
				cv.wait(lock, [&]{ return stopping || !jobs.empty(); });
				if(stopping && jobs.empty())
					return;
				job = std::move(jobs.front());
				jobs.pop_front();
				if(liveHeaders.find(job.header) == liveHeaders.end())
					continue;
			}

			AutoLodResult res;
			res.header = job.header;
			res.meshResults.resize(job.meshes.size());

			if(!job.foliageMode){
				MeshOptimize::SimplifyInput input;
				input.positions = job.positions.data();
				input.posStrideFloats = 3u;
				input.uvs = job.uvs.data();
				input.uvStrideFloats = 2u;
				input.vertexCount = job.vertexCount;
				std::vector<uint16> simplified;
				for(size_t m = 0; m < job.meshes.size(); ++m){
					const auto &mr = job.meshes[m];
					if(mr.numIndex < MeshOptimize::kAutoLodMinMeshIndices ||
					   (mr.numIndex % 3) != 0 || (mr.offset % 2) != 0 ||
					   mr.offset / 2 + mr.numIndex > job.indices.size())
						continue;
					const uint16 *srcIdx = job.indices.data() + mr.offset / 2;
					const uint32 lod1Target = ((mr.numIndex * 45u / 100u) / 3u) * 3u;
					if(lod1Target >= 12 &&
					   MeshOptimize::SimplifyIndexedMeshQem(input, srcIdx, mr.numIndex,
					                                        lod1Target, 0.0004f * job.diagSq, simplified) &&
					   simplified.size() <= size_t(mr.numIndex) * 85u / 100u){
						res.meshResults[m].lod1Offset = uint32(res.lodIndices.size() * sizeof(uint16));
						res.meshResults[m].lod1NumIndex = uint32(simplified.size());
						res.lodIndices.insert(res.lodIndices.end(), simplified.begin(), simplified.end());
					}
					const uint32 lod2Target = ((mr.numIndex * 22u / 100u) / 3u) * 3u;
					const uint32 lod2Cap = res.meshResults[m].lod1NumIndex ?
						(res.meshResults[m].lod1NumIndex * 85u / 100u) : (mr.numIndex * 70u / 100u);
					if(lod2Target >= 9 &&
					   MeshOptimize::SimplifyIndexedMeshQem(input, srcIdx, mr.numIndex,
					                                        lod2Target, 0.0025f * job.diagSq, simplified) &&
					   simplified.size() <= lod2Cap){
						res.meshResults[m].lod2Offset = uint32(res.lodIndices.size() * sizeof(uint16));
						res.meshResults[m].lod2NumIndex = uint32(simplified.size());
						res.lodIndices.insert(res.lodIndices.end(), simplified.begin(), simplified.end());
					}
				}
			}else{
				std::vector<uint16> reduced;
				for(size_t m = 0; m < job.meshes.size(); ++m){
					const auto &mr = job.meshes[m];
					if(mr.numIndex < FoliageImpostor::kMinFoliageDecimateIndices ||
					   (mr.numIndex % 3) != 0 || (mr.offset % 2) != 0 ||
					   mr.offset / 2 + mr.numIndex > job.indices.size())
						continue;
					if(FoliageImpostor::BuildDistantFoliageIndices(
						job.positions.data(), 3u,
						job.indices.data() + mr.offset / 2, mr.numIndex,
						job.vertexCount, reduced)){
						MeshOptimize::OptimizeVertexCacheForsyth(
							reduced.data(), uint32(reduced.size()), job.vertexCount);
						res.meshResults[m].lod1Offset = uint32(res.lodIndices.size() * sizeof(uint16));
						res.meshResults[m].lod1NumIndex = uint32(reduced.size());
						res.lodIndices.insert(res.lodIndices.end(), reduced.begin(), reduced.end());
					}
				}
			}

			std::lock_guard<std::mutex> lock(mutex);
			if(liveHeaders.find(res.header) != liveHeaders.end())
				results.push_back(std::move(res));
		}
	}
};

AutoLodPool gAutoLodPool;

void enqueueAutoLodSnapshot(InstanceDataHeader *header, bool foliageMode, float diagSq)
{
	AutoLodJob job;
	job.header = header;
	job.foliageMode = foliageMode;
	job.diagSq = diagSq;
	job.vertexCount = header->totalNumVertex;
	job.positions.resize(size_t(header->totalNumVertex) * 3u);
	if(!foliageMode)
		job.uvs.resize(size_t(header->totalNumVertex) * 2u);
	const auto *verts = reinterpret_cast<const WorldVertex *>(header->vertexBuffer);
	for(uint32 v = 0; v < header->totalNumVertex; ++v){
		job.positions[v * 3 + 0] = verts[v].position[0];
		job.positions[v * 3 + 1] = verts[v].position[1];
		job.positions[v * 3 + 2] = verts[v].position[2];
		if(!foliageMode){
			job.uvs[v * 2 + 0] = verts[v].texCoord[0];
			job.uvs[v * 2 + 1] = verts[v].texCoord[1];
		}
	}
	job.indices.assign(header->indexBuffer, header->indexBuffer + header->totalNumIndex);
	job.meshes.resize(header->numMeshes);
	for(uint32 m = 0; m < header->numMeshes; ++m)
		job.meshes[m] = { header->inst[m].offset, header->inst[m].numIndex };

	header->autoLodState = 2; // async in-flight
	std::lock_guard<std::mutex> lock(gAutoLodPool.mutex);
	gAutoLodPool.ensureStartedLocked();
	gAutoLodPool.liveHeaders.insert(header);
	gAutoLodPool.jobs.push_back(std::move(job));
	gAutoLodPool.cv.notify_one();
}

} // namespace

static void
cancelPendingAutoLod(const InstanceDataHeader *header)
{
	if(!header) return;
	std::lock_guard<std::mutex> lock(gAutoLodPool.mutex);
	gAutoLodPool.liveHeaders.erase(header);
}

void
drainFinishedAutoLods(void)
{
	constexpr int kMaxUploadsPerFrame = 4;
	for(int uploaded = 0; uploaded < kMaxUploadsPerFrame; ++uploaded){
		AutoLodResult res;
		bool valid = false;
		{
			std::lock_guard<std::mutex> lock(gAutoLodPool.mutex);
			while(!gAutoLodPool.results.empty()){
				res = std::move(gAutoLodPool.results.front());
				gAutoLodPool.results.pop_front();
				if(gAutoLodPool.liveHeaders.erase(res.header) > 0){
					valid = true;
					break;
				}
			}
		}
		if(!valid) break;
		InstanceDataHeader *header = res.header;
		if(!header || header->autoLodState != 2) continue;
		if(!res.lodIndices.empty() &&
		   res.meshResults.size() == header->numMeshes &&
		   uploadStaticBuffer(res.lodIndices.data(),
		                      VkDeviceSize(res.lodIndices.size() * sizeof(uint16)),
		                      VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
		                      &header->lodIbo, &header->lodIboMemory)){
			for(uint32 m = 0; m < header->numMeshes; ++m){
				header->inst[m].lod1Offset   = res.meshResults[m].lod1Offset;
				header->inst[m].lod1NumIndex = res.meshResults[m].lod1NumIndex;
				header->inst[m].lod2Offset   = res.meshResults[m].lod2Offset;
				header->inst[m].lod2NumIndex = res.meshResults[m].lod2NumIndex;
			}
			header->autoLodState = 1;
		}else{
			for(uint32 m = 0; m < header->numMeshes; ++m){
				header->inst[m].lod1Offset = header->inst[m].lod1NumIndex = 0;
				header->inst[m].lod2Offset = header->inst[m].lod2NumIndex = 0;
			}
			header->autoLodState = -1;
		}
	}
}

void
shutdownAutoLodWorkers(void)
{
	std::vector<std::thread> toJoin;
	{
		std::lock_guard<std::mutex> lock(gAutoLodPool.mutex);
		if(!gAutoLodPool.running) return;
		gAutoLodPool.stopping = true;
		gAutoLodPool.jobs.clear();
		gAutoLodPool.results.clear();
		gAutoLodPool.liveHeaders.clear();
		toJoin.swap(gAutoLodPool.workers);
		gAutoLodPool.running = false;
	}
	gAutoLodPool.cv.notify_all();
	for(auto &t : toJoin){
		if(t.joinable()) t.join();
	}
}

static void
ensureAutoLodIndices(InstanceDataHeader *header)
{
	if(!header || header->autoLodState != 0)
		return;
	if(gAutoLodBuildsThisFrame >= kAutoLodMaxBuildsPerFrame)
		return;
	if(!header->vertexBuffer || !header->indexBuffer || !header->orderBoundsValid ||
	   header->primType != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
	   header->totalNumVertex == 0 ||
	   header->totalNumIndex < MeshOptimize::kAutoLodMinGeometryIndices){
		header->autoLodState = -1;
		return;
	}
	const float dx = header->orderMax[0] - header->orderMin[0];
	const float dy = header->orderMax[1] - header->orderMin[1];
	const float dz = header->orderMax[2] - header->orderMin[2];
	const float diagSq = dx * dx + dy * dy + dz * dz;
	if(!isfinite(diagSq) || diagSq <= 1e-4f){
		header->autoLodState = -1;
		return;
	}
	++gAutoLodBuildsThisFrame;
	enqueueAutoLodSnapshot(header, false, diagSq);
}

static void
ensureFoliageDistanceIndices(InstanceDataHeader *header)
{
	if(!header || header->autoLodState != 0)
		return;
	if(gAutoLodBuildsThisFrame >= kAutoLodMaxBuildsPerFrame)
		return;
	if(!header->vertexBuffer || !header->indexBuffer || !header->orderBoundsValid ||
	   header->primType != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
	   header->totalNumVertex == 0 ||
	   header->totalNumIndex < FoliageImpostor::kMinFoliageDecimateIndices){
		header->autoLodState = -1;
		return;
	}
	++gAutoLodBuildsThisFrame;
	enqueueAutoLodSnapshot(header, true, 0.0f);
}

static bool isNamedLodModel(const char *name)
{
	return name &&
		(name[0] == 'L' || name[0] == 'l') &&
		(name[1] == 'O' || name[1] == 'o') &&
		(name[2] == 'D' || name[2] == 'd');
}

void
defaultRenderCB(Atomic *atomic, InstanceDataHeader *header)
{
	if(!gvk.inFrame || header->vbo == VK_NULL_HANDLE ||
	   header->ibo == VK_NULL_HANDLE)
		return;
	const bool32 needsAux = auxiliaryCaptureNeedsAtomic(atomic);
    // Reject before pipeline/descriptor binds, mesh iteration or draw emission.
    // Entity attribution is maintained even when per-draw GPU sampling is off.
    if(!needsAux && !gvk.sunShadowOnlyPass && getWorldOcclusionEnabled() && !vehicleAlphaPass &&
       (gInstanceOwner.entityClass == 0 || gInstanceOwner.entityClass == 3) &&
       gInstanceOwner.model >= 0 && isWorldOccludedNoAuxCheck(atomic)) return;
	drawAtomicMeshes(atomic, header, SHADER_WORLD, nil, needsAux);
}

bool32
getOpaqueOrderInterval(Atomic *atomic, OpaqueOrder::Interval &depth, bool32 staticBuilding)
{
	++gOpaqueOrderStats.candidates;
	using namespace OpaqueOrder;
	if(!gOpaqueOrderEnabled || !gvk.inFrame || !atomic)
		return Reject(gOpaqueOrderStats,Inactive);
	if(!staticBuilding) return Reject(gOpaqueOrderStats,StaticEntity);
	if(!IsDefaultCallback(atomic->renderCB,Atomic::defaultRenderCB,gOpaqueOrderDefaultWrapper))
		return Reject(gOpaqueOrderStats,Callback);
	if(dynamicObjectPass || vehicleAlphaPass ||
	   !gstate.zTestEnabled || !gstate.zWriteEnabled || gstate.alphaTestRef>=254)
		return Reject(gOpaqueOrderStats,PassState);
	rw::ObjPipeline *base=atomic->getPipeline();
	if(!base || base->platform!=PLATFORM_VULKAN) return Reject(gOpaqueOrderStats,OpaqueOrder::Pipeline);
	ObjPipeline *pipe=(ObjPipeline*)base;
	if(pipe->instanceCB!=defaultInstanceCB || pipe->renderCB!=defaultRenderCB)
		return Reject(gOpaqueOrderStats,OpaqueOrder::Pipeline);
	rw::Geometry *geo=atomic->geometry;
	if(!geo || geo->numMorphTargets!=1 || geo->lockedSinceInst ||
	   (geo->flags&rw::Geometry::NATIVE) || !geo->meshHeader)
		return Reject(gOpaqueOrderStats,OpaqueOrder::Geometry);
	// LIGHT enables per-atomic lighting; it does not imply animation or motion.
	// The game has already proved a static building, and the default pipeline
	// resolves lighting per draw. Preserve that flag and all lighting inputs.
	if(!geo->instData || geo->instData->platform!=PLATFORM_VULKAN)
		return Reject(gOpaqueOrderStats,Instance);
	InstanceDataHeader *header=(InstanceDataHeader*)geo->instData;
	if(!header->orderBoundsValid || !header->inst || header->numMeshes==0 ||
	   header->numMeshes>64 || header->serialNumber!=geo->meshHeader->serialNum)
		return Reject(gOpaqueOrderStats,Instance);
	for(uint32 i=0;i<header->numMeshes;++i){
		const InstanceData &inst=header->inst[i];
		Material *m=inst.material;
		if(inst.vertexAlpha || !m || m->color.alpha!=255)
			return Reject(gOpaqueOrderStats,MeshAlpha);
		if(MatFX::getEffects(m)!=MatFX::NOTHING) return Reject(gOpaqueOrderStats,MatFx);
		Raster *r=m->texture ? m->texture->raster : nil;
		if(r && (r->platform!=PLATFORM_VULKAN || (r->type&0xF)!=Raster::TEXTURE ||
		   (r->parent && r->parent!=r) || rasterHasAlpha(r))) return Reject(gOpaqueOrderStats,OpaqueOrder::Texture);
		if(m->texture){
			const uint32 u=m->texture->getAddressU(),v=m->texture->getAddressV();
			if((u!=rw::Texture::WRAP&&u!=rw::Texture::MIRROR&&u!=rw::Texture::CLAMP)||
			   (v!=rw::Texture::WRAP&&v!=rw::Texture::MIRROR&&v!=rw::Texture::CLAMP))
				return Reject(gOpaqueOrderStats,Address);
		}
	}
	if(!atomic->getFrame()) return Reject(gOpaqueOrderStats,Projection);
	Matrix *ltm=atomic->getFrame()->getLTM();
	float object[16]={ltm->right.x,ltm->right.y,ltm->right.z,0,
		ltm->up.x,ltm->up.y,ltm->up.z,0,ltm->at.x,ltm->at.y,ltm->at.z,0,
		ltm->pos.x,ltm->pos.y,ltm->pos.z,1};
	const SceneData *scene=getSceneData();
	static float32 cachedViewProj[2][16];
	static float32 cachedWorldToPlay[16];
	static float32 cachedWorldToClip[2][16];
	static bool32 worldToClipValid=0;
	if(!worldToClipValid ||
	   memcmp(cachedViewProj,scene->viewProj,sizeof(cachedViewProj))!=0 ||
	   memcmp(cachedWorldToPlay,gvk.worldToPlay,sizeof(cachedWorldToPlay))!=0){
		memcpy(cachedViewProj,scene->viewProj,sizeof(cachedViewProj));
		memcpy(cachedWorldToPlay,gvk.worldToPlay,sizeof(cachedWorldToPlay));
		for(int eye=0;eye<2;++eye)
			multiplyMatrix(cachedWorldToClip[eye],scene->viewProj[eye],gvk.worldToPlay);
		worldToClipValid=1;
	}
	const float sx=header->orderMax[0]-header->orderMin[0];
	const float sy=header->orderMax[1]-header->orderMin[1];
	const float sz=header->orderMax[2]-header->orderMin[2];
	float clipMatrix[16];
	for(int eye=0;eye<2;++eye){
		multiplyMatrix(clipMatrix,cachedWorldToClip[eye],object);
		const float bz=clipMatrix[2]*header->orderMin[0]+clipMatrix[6]*header->orderMin[1]+clipMatrix[10]*header->orderMin[2]+clipMatrix[14];
		const float bw=clipMatrix[3]*header->orderMin[0]+clipMatrix[7]*header->orderMin[1]+clipMatrix[11]*header->orderMin[2]+clipMatrix[15];
		const float dxz=clipMatrix[2]*sx, dxw=clipMatrix[3]*sx;
		const float dyz=clipMatrix[6]*sy, dyw=clipMatrix[7]*sy;
		const float dzz=clipMatrix[10]*sz, dzw=clipMatrix[11]*sz;
		depth.nearDepth[eye]=1;depth.farDepth[eye]=0;
		for(int corner=0;corner<8;++corner){
			const float z=bz+((corner&1)?dxz:0.0f)+((corner&2)?dyz:0.0f)+((corner&4)?dzz:0.0f);
			const float w=bw+((corner&1)?dxw:0.0f)+((corner&2)?dyw:0.0f)+((corner&4)?dzw:0.0f);
			if(!isfinite(w)||!isfinite(z)||w<=0.001f) return Reject(gOpaqueOrderStats,Projection);
			const float d=z/w;
			if(!isfinite(d)||d<0||d>1) return Reject(gOpaqueOrderStats,Projection);
			depth.nearDepth[eye]=fminf(depth.nearDepth[eye],d);
			depth.farDepth[eye]=fmaxf(depth.farDepth[eye],d);
		}
	}
	++gOpaqueOrderStats.eligible;
	return 1;
}

void
ObjPipeline::init(void)
{
	this->rw::ObjPipeline::init(PLATFORM_VULKAN);
	this->impl.instance = vulkan::instance;
	this->impl.uninstance = vulkan::uninstance;
	this->impl.render = vulkan::render;
	this->instanceCB = nil;
	this->uninstanceCB = nil;
	this->renderCB = nil;
}

ObjPipeline *
ObjPipeline::create(void)
{
	ObjPipeline *pipe = rwNewT(ObjPipeline, 1, MEMDUR_GLOBAL);
	pipe->init();
	return pipe;
}

ObjPipeline *
makeDefaultPipeline(void)
{
	ObjPipeline *pipe = ObjPipeline::create();
	pipe->instanceCB = defaultInstanceCB;
	pipe->uninstanceCB = defaultUninstanceCB;
	pipe->renderCB = defaultRenderCB;
	return pipe;
}

}
}

#else

namespace rw {
namespace vulkan {
void *destroyNativeGeometryData(void *object, int32, int32) { return object; }
}
}

#endif
