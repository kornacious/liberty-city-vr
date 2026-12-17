#pragma once
#include "GpuPassProfile.h"
#include "AtomicSubmission.h"
#include "OpaqueMeshBatch.h"
#include "StaticReuseAudit.h"
#include "StaticInstances.h"
#include "WorldBackface.h"
#include "WorldOcclusion.h"
#include "OpaqueOrder.h"
#include "UniformAlphaPolicy.h"

#ifdef RW_VULKAN
#include <vulkan/vulkan.h>
#endif

namespace rw {

#ifdef RW_VULKAN
// The OpenXR platform layer creates the Vulkan instance and device through
// (xrCreateVulkanInstanceKHR / xrCreateVulkanDeviceKHR) so it can inject the
// extensions it needs to share swapchain images. Both Quest and Windows Vulkan
// therefore adopt an existing device rather than choosing their own GPU.
struct EngineOpenParams
{
	VkInstance instance;
	VkPhysicalDevice physicalDevice;
	VkDevice device;
	bool32 fragmentStoresAndAtomicsEnabled;
	bool32 fragmentDensityMapEnabled;
	bool32 fragmentShadingRateEnabled;
	bool32 vrsLayered;
	uint32 vrsTexelWidth;
	uint32 vrsTexelHeight;
	bool32 bindlessTexturesEnabled;
	bool32 hasEnabledFeatures;
	VkPhysicalDeviceFeatures enabledFeatures;
	float32 maxSamplerAnisotropy;
	uint32 queueFamilyIndex;
	VkQueue queue;
	uint32 transferQueueFamilyIndex;
	VkQueue transferQueue;
	bool32 hasDedicatedTransferQueue;

	// Colour target description owned by the OpenXR layer. viewCount is 2 for
	// the multiview stereo path and 1 for any mono pass.
	uint32 width;
	uint32 height;
	float32 renderScaleEffectivePercent;
	// Optional private scene target. Phase-one temporal diagnostics keep it at
	// native resolution; future SGSR2 modes may render it below the OpenXR
	// output. Zero preserves the original native-resolution path.
	uint32 sceneWidth;
	uint32 sceneHeight;
	uint32 sgsrMode;
	// Requested scene raster sample count. The backend validates it against
	// colour and depth limits and falls back to one sample if unsupported.
	uint32 sceneSampleCount;
	// How far the finished frame is reduced before the vehicle reflection
	// samples it: 2, 4 or 8. One reads the full image, which is what the
	// reflection did before the reduced copy existed. Anything else
	// falls back to 4.
	uint32 sceneReflectionDivisor;
	uint32 viewCount;
	VkFormat colourFormat;
};
#endif

namespace vulkan {
// Physical optic: one current-frame magnified scene, shared by both eyes.
// The game supplies world-space lens position and bore-aligned axes.
void setPhysicalScopeWanted(bool32 wanted);
// Persistent VkPipelineCache storage path (optional). Call before device/state init.
void setPipelineCachePath(const char *path);
void savePipelineCache(void);
void setPhysicalScopeFrame(const float32 position[3], const float32 right[3],
                           const float32 up[3], const float32 forward[3],
                           float32 verticalFov, float32 aspect);
Raster *getPhysicalScopeRaster(void);

// LovePad 2001 rear-facing camera viewfinder and high-res single-shot capture.
void setPdaCameraWanted(bool32 wanted);
bool32 isPdaCameraCaptureActive(void);
void setPdaCameraFrame(const float32 position[3], const float32 right[3],
                       const float32 up[3], const float32 forward[3],
                       float32 verticalFov, float32 aspect);
Raster *getPdaCameraRaster(void);
bool32 requestPdaCameraCapture(int32 width, int32 height);
bool32 pollPdaCameraCapture(uint8 **rgbaOut, int32 *widthOut, int32 *heightOut);
void releasePdaCameraCapture(uint8 *rgba);
void getSceneResolution(int32 *widthOut, int32 *heightOut);
bool32 writeRgbaPng(const char *path, const uint8 *rgba, int32 width, int32 height);

enum { VEHICLE_MIRROR_COUNT = 3, VEHICLE_MIRROR_RESOLUTION_COUNT = 3 };
// Mirror basis uses world-space screen right and up, with the normal facing the driver.
void beginVehicleMirrors(bool32 resetHistory = 0);
void getVehicleMirrorResolution(int32 mirror, int32 resolution, int32 &width, int32 &height);
bool32 setVehicleMirrorFrame(int32 mirror, const float32 centre[3],
    const float32 right[3], const float32 up[3], const float32 normal[3],
    float32 halfWidth, float32 halfHeight, const float32 head[3],
    float32 drawDistance = 100.0f, int32 resolution = 1, uint32 updateInterval = 1);
bool32 isVehicleMirrorWorldSphereVisible(const float32 centre[3], float32 radius);
Raster *getVehicleMirrorRaster(int32 mirror);
void endVehicleMirrorCapture(void);
// 0 world, 1 excluded (PDA/misc), 2 deferred lens/reticle.
enum {
	AUXILIARY_DRAW_MIRROR_HAND = 3,
	AUXILIARY_DRAW_VR_WEAPON = 4,
	AUXILIARY_DRAW_PDA_ONLY = 5,
	AUXILIARY_DRAW_EXCLUDE_PDA = 6
};
int32 setPhysicalScopeDrawRole(int32 role);

void registerPlatformPlugins(void);
void registerNativeRaster(void);
extern int32 nativeRasterOffset;

Raster *rasterCreate(Raster *raster);
uint8 *rasterLock(Raster *raster, int32 level, int32 lockMode);
void rasterUnlock(Raster *raster, int32 level);
int32 rasterNumLevels(Raster *raster);
bool32 rasterHasGeneratedMips(Raster *raster);
void setRasterForceAutoMipmaps(Raster *raster, bool32 enabled);
bool32 imageFindRasterFormat(Image *image, int32 type,
                             int32 *width, int32 *height,
                             int32 *depth, int32 *format);
bool32 rasterFromImage(Raster *raster, Image *image);
Image *rasterToImage(Raster *raster);
void setRasterHasAlpha(Raster *raster, bool32 hasAlpha);
bool32 rasterHasAlpha(Raster *raster);
bool32 rasterHasNormalizedAlpha(const Raster *raster);
void sealNativeTextureAlpha(Raster *raster);

// Vehicle alpha atomics can contain both opaque bodywork and transparent
// side-window meshes.  The game scopes this flag to its vehicle alpha list so
// the Vulkan object pipeline can keep depth writes for the body while leaving
// the glass out of the depth buffer.
void setVehicleAlphaPass(bool32 enabled);
bool32 setHideVehicleWindows(bool32 enabled);
bool32 getHideVehicleWindows();
// Marks the synchronous entity/clump submission as a moving game object.
// Used only by the optional temporal diagnostic path.
void setDynamicObjectPass(bool32 enabled);

// Compressed uploads. Adreno exposes ASTC and ETC2 natively but not BC/DXT,
// which is what every Vice City TXD actually contains, so the DXT path has to
// transcode on the way in. See vkraster.cpp.
bool32 allocateCompressed(Raster *raster, int32 dxt, int32 numLevels,
                          bool32 hasAlpha);
bool32 deviceSupportsBC(void);

// Bytes currently held by texture images.
size_t getTextureMemoryUsed(void);

void *destroyNativeData(void *object, int32 offset, int32 size);

// ---------------------------------------------------------------------------
// Object pipeline
// ---------------------------------------------------------------------------

struct InstanceData
{
	uint32 numIndex;
	uint32 minVert;
	int32 numVertices;
	Material *material;
	bool32 vertexAlpha;
	uint32 offset;		// byte offset into the index buffer
	uint32 lod1Offset, lod1NumIndex;
	uint32 lod2Offset, lod2NumIndex;
	uint32 wireOffset, wireCount;
	StaticMeshVisibility::Bounds visibilityBounds;
};

struct InstanceDataHeader : rw::InstanceDataHeader
{
	uint32 serialNumber;
	uint32 numMeshes;
	uint32 totalNumIndex;
	uint32 totalNumVertex;
	uint32 primType;	// VkPrimitiveTopology

	uint16 *indexBuffer;	// CPU copies, kept so a mesh change can reinstance
	uint8 *vertexBuffer;

#ifdef RW_VULKAN
	VkBuffer vbo;
	VkDeviceMemory vboMemory;
	VkDeviceSize vboAttribOffset;
	VkBuffer ibo;
	VkDeviceMemory iboMemory;
	VkBuffer lodIbo;
	VkDeviceMemory lodIboMemory;
	VkBuffer wireIbo;
	VkDeviceMemory wireMemory;
#else
	void *vbo, *vboMemory, *ibo, *iboMemory, *lodIbo, *lodIboMemory;
#endif

	InstanceData *inst;
	float32 orderMin[3], orderMax[3];
	bool32 orderBoundsValid;
	int32 backfaceCertificate; // -1 untested; reset whenever geometry is instanced
	float32 backfaceOpenMaxZ;
	uint32 lastInstanceFrame;
	uint16 lastFrameDraws;
	uint16 currentFrameDraws;
	int8 autoLodState; // 0 = pending, 1 = ready, -1 = ineligible
	WorldOcclusion::SourceCache occlusionSource;
	void *arrayBatches;
};

class ObjPipeline : public rw::ObjPipeline
{
public:
	void init(void);
	static ObjPipeline *create(void);

	void (*instanceCB)(Geometry *geo, InstanceDataHeader *header, bool32 reinstance);
	void (*uninstanceCB)(Geometry *geo, InstanceDataHeader *header);
	void (*renderCB)(Atomic *atomic, InstanceDataHeader *header);
};

void defaultInstanceCB(Geometry *geo, InstanceDataHeader *header, bool32 reinstance);
void defaultUninstanceCB(Geometry *geo, InstanceDataHeader *header);
void defaultRenderCB(Atomic *atomic, InstanceDataHeader *header);
void freeInstanceData(Geometry *geometry);
void *destroyNativeGeometryData(void *object, int32 offset, int32 size);

ObjPipeline *makeDefaultPipeline(void);

// Skinned geometry. Declared here, next to the default pipeline, so skin.cpp
// can reach it the same way it reaches every other platform's.
void initSkin(void);
ObjPipeline *makeSkinPipeline(void);

// Environment-mapped materials (vehicle bodies). Same arrangement for
// matfx.cpp.
void initMatFX(void);
ObjPipeline *makeMatFXPipeline(void);

// Immediate-mode vertex layouts. Kept backend-owned, matching how the D3D12
// backend defines its own rather than borrowing the D3D9 ABI.
struct Im3DVertex
{
	V3d position;
	uint32 color;
	float32 u, v;

	void setX(float32 value) { position.x = value; }
	void setY(float32 value) { position.y = value; }
	void setZ(float32 value) { position.z = value; }
	void setColor(uint8 r, uint8 g, uint8 b, uint8 a) {
		color = ((uint32)a << 24) | ((uint32)b << 16) |
		        ((uint32)g << 8) | (uint32)r;
	}
	void setU(float32 value) { u = value; }
	void setV(float32 value) { v = value; }

	float32 getX(void) { return position.x; }
	float32 getY(void) { return position.y; }
	float32 getZ(void) { return position.z; }
	RGBA getColor(void) {
		return makeRGBA(color & 0xFF, (color >> 8) & 0xFF,
		                (color >> 16) & 0xFF, (color >> 24) & 0xFF);
	}
	float32 getU(void) { return u; }
	float32 getV(void) { return v; }
};

struct Im2DVertex
{
	float32 x, y, z, w;
	uint32 color;
	float32 u, v;

	void setScreenX(float32 value) { x = value; }
	void setScreenY(float32 value) { y = value; }
	void setScreenZ(float32 value) { z = value; }
	void setCameraZ(float32 value) { w = value; }
	void setRecipCameraZ(float32 value) { w = 1.0f/value; }
	void setColor(uint8 r, uint8 g, uint8 b, uint8 a) {
		color = ((uint32)a << 24) | ((uint32)b << 16) |
		        ((uint32)g << 8) | (uint32)r;
	}
	void setU(float32 value, float32) { u = value; }
	void setV(float32 value, float32) { v = value; }

	float32 getScreenX(void) { return x; }
	float32 getScreenY(void) { return y; }
	float32 getScreenZ(void) { return z; }
	float32 getCameraZ(void) { return w; }
	float32 getRecipCameraZ(void) { return 1.0f/w; }
	RGBA getColor(void) {
		return makeRGBA(color & 0xFF, (color >> 8) & 0xFF,
		                (color >> 16) & 0xFF, (color >> 24) & 0xFF);
	}
	float32 getU(void) { return u; }
	float32 getV(void) { return v; }
};

// ---------------------------------------------------------------------------
// Frame interface driven by the OpenXR layer.
//
// The Vulkan backend does not own a swapchain: OpenXR hands it a colour image
// per frame. beginFrame binds that image and opens the multiview render pass;
// endFrame closes it and submits. Everything the game draws in between goes to
// both eyes in a single pass.
// ---------------------------------------------------------------------------
#ifdef RW_VULKAN
void setSpaceWarpTargets(VkImageView motionView, VkImageView depthView,
                         uint32 width, uint32 height, VkFormat depthFormat,
                         float32 playSpaceRadius = 0.95f);
bool32 wasSpaceWarpRecorded(void);
bool32 wasSpaceWarpHistoryValid(void);
void getSpaceWarpAppDeltaPose(float32 posOut[3], float32 quatOut[4]);
void setDepthLayerTarget(VkImageView depthView, uint32 width, uint32 height,
                         VkFormat depthFormat,
                         VkImage depthImage = VK_NULL_HANDLE,
                         bool32 supportsTransferDst = 0);
bool32 wasDepthLayerRecorded(void);
bool32 beginFrame(VkImage colourImage, VkImageView colourView,
                  VkImageView foveationView = VK_NULL_HANDLE);
#endif
void endFrame(void);
void setPlayerInVehicle(bool32 inVehicle);

// Pose late-latching hook invoked right before GPU queue submission so
// SceneData::viewProj and head-locked Im2D matrices reflect the latest HMD pose.
typedef bool32 (*LateLatchCallback)(float32 outViewProj[2][16],
                                    float32 outIm2dWorld[16],
                                    float32 outHeadPos[3]);
void setLateLatchCallback(LateLatchCallback cb);

// Dynamic Resolution Scaling (sub-rect viewport/scissor inside swapchain).
void setDynamicRenderExtent(uint32 width, uint32 height);
void getDynamicRenderExtent(uint32 *outWidth, uint32 *outHeight);

// Lightweight half-res horizon-based ambient occlusion (PCVR).
void setGtaoEnabled(bool32 enabled);
bool32 getGtaoEnabled(void);
bool32 isGtaoActive(void);

// Native profiler support. GPU time brackets the render command buffer,
// including wrist/scope targets and resolve/post-processing. The value
// returned is from the latest completed submission, never a CPU-frame-time
// estimate. Unsupported devices return false from getGpuFrameTimeMs.
void setGpuFrameTimingEnabled(bool32 enabled);
bool32 getGpuFrameTimeMs(float32 *milliseconds);
// Delayed sampled results identify the CPU capture frame that submitted them.
void setGpuProfileFrame(uint64 frameId,uint64 startNs);
void beginGpuProfilePass(uint32 pass);
void endGpuProfilePass(uint32 pass);
void countGpuProfileDraw(uint32 count=0,uint32 topology=~0u,uint32 flags=0);
bool32 gpuProfileSampling(void);
bool32 beginGpuProfileEntity(int32 model,int32 entityClass,const char *name,uint32 flags);
void endGpuProfileEntity(void);
bool32 getGpuPassProfile(GpuPassProfile::Result *out);

// CPU timings for this frame's backend begin, not asynchronous GPU samples.
// Collected only while the native profiler is enabled. A failed/skipped begin
// leaves valid false so stale measurements cannot be attributed to a new frame.
struct FrameBeginStats {
	bool32 valid;
	float32 totalMs, pipelineMs, fenceWaitMs, timestampMs, retirementMs, setupMs, wristMs;
	uint32 pipelineRequests, pipelinesCreated, pipelineFailures;
	uint32 retiredBuffers, retiredImages, retiredDescriptors, uploadCommands;
	uint32 framebufferCreated;
	uint64 lastPipelineKey;
};
bool32 getFrameBeginStats(FrameBeginStats *out);
void resetFrameBeginStats(void);
using AtomicSubmissionStats = AtomicSubmission::Stats;
void resetAtomicSubmissionStats(void);
AtomicSubmissionStats getAtomicSubmissionStats(void);
UniformAlphaPolicy::BoundStats getAlphaBoundStats(void);
void setWorldOcclusionEnabled(bool32 enabled);
void setFxaaIntegerStencilEnabled(bool32 enabled);
bool32 getFxaaIntegerStencilEnabled(void);
bool32 getFxaaIntegerStencilActive(void);
bool32 getWorldOcclusionEnabled(void);
bool32 isDefaultWorldRenderCallback(Atomic *atomic);
void resetWorldOcclusion(void);
bool32 beginWorldOcclusion(void);
void addWorldOccluder(Atomic *atomic, int32 model=-1);
void finishWorldOcclusion(void);
bool32 isWorldOccluded(Atomic *atomic);
bool32 isWorldBoundsOccluded(const float32 minWorld[3], const float32 maxWorld[3],
                             float32 expandMeters = 0.0f);
void ingestGpuWorldOcclusion(const float32 *cells64x64, uint32 viewCount,
                             const float32 viewProj[2][16],
                             const float32 worldToPlay[16],
                             const float32 headPos[3],
                             const float32 headQuat[4]);
void clearGpuWorldOcclusion(void);
bool32 isGpuWorldOcclusionActive(void);
bool32 shouldRecordGpuWorldOcclusion(void);
WorldOcclusion::Stats getWorldOcclusionStats(void);
WorldOcclusion::Preview getWorldOcclusionPreview(void);
void setWorldBackfaceEnabled(bool32 enabled);
bool32 getWorldBackfaceEnabled(void);
WorldBackface::Stats getWorldBackfaceStats(void);
void setStaticInstancesEnabled(bool32 enabled);
bool32 getStaticInstancesEnabled(void);
void setStaticSubmissionCacheEnabled(bool32 enabled);
bool32 getStaticSubmissionCacheEnabled(void);
void setStaticMeshCullEnabled(bool32 enabled);
bool32 getStaticMeshCullEnabled(void);
void setStaticArrayBatchEnabled(bool32 enabled);
bool32 getStaticArrayBatchEnabled(void);
void setCrossArrayBatchEnabled(bool32 enabled);
bool32 getCrossArrayBatchEnabled(void);
StaticArrayBatch::Stats getStaticArrayBatchStats(void);
void getStaticArrayOccupancy(StaticArrayBatch::Occupancy &out);
void setStaticArrayResidencySampling(bool enabled);
void setCrossArrayTimingSampling(bool enabled);
void getStaticArrayResidencyStats(StaticArrayBatch::ResidencyStats &out);
StaticInstances::Stats getStaticInstancesStats(void);
void flushStaticInstances(void);
// Hidden-line geometry fills depth first; edges replay after world/effects.
void flushDebugWires(void);
void discardDebugWires(void);
bool32 beginStaticInstanceEntity(int32 model,int32 entityClass,const char *name,uint32 flags,
                                 bool32 classicFoliage=0);
void endStaticInstanceEntity(void);
void resetStaticReuseSample(bool32 sampled,uint64 sourceFrame);
void staticReuseBoundary(void);
void finishStaticReuseDraw(void);
StaticReuseAudit::Stats getStaticReuseStats(void);
void setOpaqueMeshBatchEnabled(bool32 enabled);
bool32 getOpaqueMeshBatchEnabled(void);
OpaqueMeshBatch::Stats getOpaqueMeshBatchStats(void);
void setMaskedAlphaPassSkipEnabled(bool32 enabled);
bool32 getMaskedAlphaPassSkipEnabled(void);
void setClassicFoliageCutoutEnabled(bool32 enabled);
bool32 getClassicFoliageCutoutEnabled(void);
void setAutoLodEnabled(bool32 enabled);
bool32 getAutoLodEnabled(void);
void setBindlessWorldEnabled(bool32 enabled);
bool32 getBindlessWorldEnabled(void);

// True only when the most recent DEVICEOPEN failed while creating one of the
// full-resolution colour/depth targets or its framebuffer. This lets the
// Android shell safely distinguish a render-scale recovery case from an
// unrelated game-data or plugin initialisation failure.
bool32 didLastDeviceOpenFailForRenderTarget(void);

// Per-eye view-projection matrices for the multiview uniform block.
void setStereoViewProjection(const float32 left[16], const float32 right[16]);
// Horizontal OpenXR eye FOV used by SGSR2's depth-disocclusion tolerance.
// Kept separate because setStereoViewProjection receives projection*view,
// from which the projection scale cannot be recovered after head rotation.
void setSgsrHorizontalFovDegrees(float32 degrees);

// Places the Im2D screen plane in the world. Maps screen pixel coordinates to
// a quad in front of the head, so both eyes project it and it converges.
// planeDistance is where that plane sits and eye the viewer position, both in
// play space: they let a screen vertex carrying its own camera depth be put
// back at its true world position instead of flattened onto the plane.
void setIm2DTransform(const float32 transform[16], float32 planeDistance,
                      const float32 eye[3]);

// Scales immediate-mode UI vertices around the render-target centre. The game
// enables this only while drawing the immersive gameplay interface, keeping
// world-space sprites and theater/menu frames on their exact projection.
void setIm2DSafeAreaScale(float32 scale);
// Scope-only plane converging at a game-world target. Null restores normal UI.
void setImmediate2DScopeTarget(const float32 *target, float32 x, float32 y);

// Wrist panels.
//
// Interface that is not part of the head-locked plane: it renders into small
// private textures, before the frame's multiview pass opens, and the game
// hangs one textured quad each off the player's wrists. Being real geometry
// out there, they are depth tested against the arm and the scene.
//
// setWristPanelRenderer installs the callback that issues a panel's Im2D
// draws. It is invoked with that panel's target open and the model slot
// mapping screen pixels straight onto it, so the same code that draws the flat
// interface draws this one. The request is one-shot: the game re-arms it every
// frame the panel is visible, so a paused or menu frame stops rendering it.
enum {
	WRIST_PANEL_MAP = 0,
	WRIST_PANEL_STATUS,
	WRIST_PANEL_CLOCK,
	WRIST_PANEL_AMMO,
	WRIST_PANEL_COUNT
};
void setWristPanelRenderer(int32 panel, void (*renderer)(void));
void setWristPanelWanted(int32 panel, bool32 wanted);
// The finished panel. Null until its first offscreen render has completed.
Raster *getWristPanelRaster(int32 panel);
void setIm2DSafeAreaTransform(float32 scaleX, float32 scaleY,
                              float32 offsetX, float32 offsetY);

// Radar tiles use the original RenderWare depth-mask trick: four invisible
// corner fans write depth, then the map is accepted only inside the circle.
// The role is supplied per immediate-mode draw by the game renderer.

// Suspends the safe-area remap for the draws in between. The wrist minimap
// quad carries a transform of its own onto the arm, and scaling its screen
// coordinates around the panel centre would drag it off the wrist.
void setIm2DSafeAreaSuspended(bool32 suspended);
void setImmediate2DStrictDepth(bool32 enabled);
// Scope loading artwork to the complete eye images, using game screen pixels.
// Disable immediately after drawing so normal HUD geometry keeps its VR plane.
void setImmediate2DFullscreen(bool32 enabled, float32 width, float32 height);
// A single head-centred loading plane, shared by the two eye projections.
void setLoadingScreenPlane(const float32 transform[16], float32 width, float32 height, bool32 theater);
void setImmediate2DLoadingArtwork(bool32 enabled);
bool32 getImmediate2DStrictDepth(void);

// Mid-eye pose in play space this frame: position plus yaw about the vertical
// (0 = play forward -Z, positive turning left). The world transform pins the
// anchor to it, so turning in place pivots around the player's head instead
// of around the Guardian origin.
void setHeadPose(const float32 position[3], float32 yaw,
                 const float32 quat[4]);
// Raw physical mid-eye position in play space, independent of anchor latches or
// height locks. Returns 0 before the first head pose arrives.
bool32 getHeadPosePosition(float32 position[3]);
// Cockpit neutral tracking pose, independent of current physical head motion.
bool32 getFirstPersonNeutralPose(float32 position[3], float32 *yaw);
// Keep the mono eye at its anchor while retaining headset rotation and stereo IPD.
void setFirstPersonPositionLocked(bool32 locked);
void setFirstPersonHeightLocked(bool32 locked);
bool32 consumeFirstPersonRoomscale(const float32 worldDelta[3]);

// The current first person VIEW expressed in game world axes: where the
// player is actually looking, head orientation composed onto the anchor.
// Fails (returns 0) when first person is inactive. rwRight follows the
// RenderWare camera convention (it points to the viewer's LEFT), matching
// what BeginEye writes into the camera frame on the desktop.
bool32 getFirstPersonViewFrame(float32 rwRight[3], float32 rwUp[3],
                               float32 rwAt[3], float32 position[3]);

// Raw predicted OpenXR eye poses for the current immersive frame. They are
// converted through the same first-person anchor as the centre HMD frame so
// game-side systems can build independent left/right camera contexts.
void setFirstPersonEyePoses(const float32 positions[2][3],
                            const float32 orientations[2][4]);
void clearFirstPersonEyePoses(void);
bool32 getFirstPersonEyeViewFrame(uint32 eye, float32 rwRight[3],
                                  float32 rwUp[3], float32 rwAt[3],
                                  float32 position[3]);

// Converts an OpenXR pose expressed in the current play space into Vice
// City's world. Axes are the controller's local +X, +Y and forward -Z. This
// uses the exact same first-person anchor as world rendering, keeping native
// Quest hands rigidly registered with both eyes and the game world.
bool32 playPoseToFirstPersonWorld(const float32 playPosition[3],
                                  const float32 playQuaternion[4],
                                  float32 worldRight[3],
                                  float32 worldUp[3],
                                  float32 worldForward[3],
                                  float32 worldPosition[3]);

// Converts a direction from Vice City's world axes back into the current
// OpenXR play-space axes. Translation is deliberately ignored. Physical
// controls use this to freeze a reference frame that cannot be moved by the
// animated vehicle or first-person anchor later in the grab.
bool32 firstPersonWorldVectorToPlay(const float32 worldVector[3],
                                    float32 playVector[3]);

// The exact inverse of playPoseToFirstPersonWorld's position mapping: hands a
// world position the game produced back to the OpenXR-space layers.
bool32 firstPersonWorldPositionToPlay(const float32 worldPosition[3],
                                      float32 playPosition[3]);

// Tests a game-world bounding sphere against the exact asymmetric OpenXR
// projection of both eyes. Returns true when either eye can see any part of
// the sphere, and fails open while first-person/stereo state is unavailable.
// angularMarginTangent covers late head motion and imperfect legacy bounds
// without reverting to the old very wide centre-eye cone.
bool32 isFirstPersonWorldSphereVisibleInStereo(
    const float32 worldCentre[3], float32 radius,
    float32 angularMarginTangent);
// Tighter building test than a bounding sphere. The eight points are an
// oriented world-space box; visibility is the union of both physical eyes.
bool32 isFirstPersonWorldBoxVisibleInStereo(
    const float32 worldCorners[8][3], float32 angularMarginTangent);

// First person: anchor the view on the player's head in the game world
// instead of on the follow camera. headingYaw is the character's (or the
// vehicle's) facing in world (radians, atan2(fwd.y, fwd.x)). On activation
// the player's current physical facing is latched to it, so they start
// looking the way the character faces. With followHeading set the anchor
// tracks headingYaw every frame -- cockpit behaviour for vehicles -- and a
// change of followHeading re-latches, so entering a car starts looking down
// its nose. Passing active=false falls back to the camera anchor.
// preserveTracking keeps the existing physical pose reference when temporarily
// entering/leaving the knockdown tilt basis; it never skips initial activation.
void setFirstPersonAnchor(const float32 headWorld[3], float32 headingYaw,
                          bool32 followHeading, bool32 active,
                          bool32 preserveTracking = 0);

// Vehicle variant of setFirstPersonAnchor. right/up/forward are the
// vehicle's orthonormal world axes. It preserves pitch and roll while still
// applying the physical-yaw latch used by cockpit mode.
void setFirstPersonAnchorBasis(const float32 headWorld[3],
                               const float32 right[3],
                               const float32 up[3],
                               const float32 forward[3],
                               float32 headingYaw, bool32 active,
                               bool32 preserveTracking = 0);

// View direction in game-world yaw while first person is active. Returns 0
// when inactive. Lets the pad layer make stick movement view-relative.
bool32 getFirstPersonViewYaw(float32 *yawOut);

// HMD yaw relative to the facing direction latched when first-person mode was
// entered or recentered. This is the stable basis used by head-relative
// locomotion; vehicle heading and world heading are deliberately excluded.
bool32 getFirstPersonLocalHeadYaw(float32 *yawOut);

// Sky colour for the frame; used as the render pass clear colour so the sky
// covers the full view rather than the 2D panel.
void setClearColour(uint8 red, uint8 green, uint8 blue);
// Camera fade applied after colour grading, across both complete eye images.
void setScreenFade(uint8 red, uint8 green, uint8 blue, uint8 alpha);
// Radial comfort tunneling vignette strength in [0.0, 1.0] (applied in post-FX
// display output only, never baked into temporal history).
void setComfortVignette(float32 strength);

// Distance fog for world, skinned and im3d geometry. start is where it
// begins and end is the far clip it reaches full strength at; the colour
// comes from the FOGCOLOR render state the game already sets each frame.
void setFogParams(float32 start, float32 end);

// Final-image colour treatment. Mode 0 is a plain resolve and mode 1 is
// GTA III's POSTFX_NORMAL filter (reproducing re3 colourfilterIII). The filter
// runs once for both multiview layers after all world and 2D rendering has completed.
void setPostFx(uint32 mode, uint32 red, uint32 green, uint32 blue, uint32 alpha,
               float32 intensity);
void setPostFx(uint32 mode, uint32 red, uint32 green, uint32 blue,
               float32 intensity);
void setFxaaEnabled(bool32 enabled);
void setSpatialAaMode(uint32 mode);
// Build a mip chain for textures whose TXD shipped a single level.
// Read when a raster is created, so it applies to what streams in next.
void setGenerateMipmaps(bool32 enabled);
// Immediate A/B control for proven-opaque world pipeline selection.
void setOpaqueWorldAlphaFastPathEnabled(bool32 enabled);
bool32 getOpaqueWorldAlphaFastPathEnabled(void);
void setOpaqueOrderEnabled(bool32 enabled);
bool32 getOpaqueOrderEnabled(void);
// Register only a game callback audited to delegate unchanged to the default
// renderer. Unknown/custom callbacks remain barriers; nil clears registration.
void setOpaqueOrderDefaultRenderWrapper(Atomic::RenderCB callback);
// The game must prove this is a static building before calling; geometry
// lighting flags do not establish entity type or motion. False fails closed.
bool32 getOpaqueOrderInterval(Atomic *atomic, OpaqueOrder::Interval &depth, bool32 staticBuilding);
void recordOpaqueOrderSwaps(uint32 swaps);
OpaqueOrder::Stats getOpaqueOrderStats(void);
// The PS2 two-pass alpha rule. On by default: without it masked
// geometry writes depth for colour it never draws.
void setPs2AlphaTestEnabled(bool32 enabled);
bool32 getPs2AlphaTestEnabled(void);
// The game's dynamic light list for this frame, world space, applied per
// pixel by the world, skin and vehicle pipelines. The fixed-function original
// only ever bent these into extra directionals for peds and vehicles; the
// backend keeps the same falloff and cone rules but lets the world receive
// them too. Push zero lights to switch the effect off; anything past
// MAX_POINT_LIGHTS is dropped, so hand over the nearest ones first.
// glowStrength additionally draws each light as a soft cloud where the view
// ray passes near it, so a source reads in the air and not only as a pool on
// surfaces; zero disables the term, 0.14 is the tuned baseline.
enum { MAX_POINT_LIGHTS = 16 };
struct PointLight
{
	float32 position[3];
	float32 radius;
	float32 colour[3];
	// A cone along direction, opened the way CPointLights' directional
	// lights are; direction is ignored for omni lights.
	bool32 spot;
	float32 direction[3];
};
void setPointLights(const PointLight *lights, uint32 count,
                    float32 glowStrength);
// Reflections on materials that carry a MatFX env map -- vehicle
// bodywork and chrome. The previous frame is reprojected onto the body,
// over a panorama of the streak art the DFF references where that
// lookup has no answer. The original drew these with a second textured
// pass this backend never implemented, so without it they have none.
void setCarReflectionsEnabled(bool32 enabled);
// How strong the reflection layer reads. intensity scales the whole env
// addition -- 1.0 is the tuned baseline, lower takes the glassy sheen off
// the paint. ssrStrength scales only the previous-frame lookup's weight
// within it: 1.0 is the baseline, 0 removes the live surroundings entirely
// and leaves every car on the panorama, the way the original's env pass
// behaved. ssrDistance keeps that live part within so many metres of the
// eye, fading to the panorama past it; pass something huge for no limit.
void setCarReflectionParams(float32 intensity, float32 ssrStrength,
                            float32 ssrDistance);
// Modern water: per-pixel ripples, Fresnel, the same previous-frame
// reflection the cars use, and a sun glint, on the water immediate-mode
// draws. The game marks those draws through setIm3DWater (driven by the
// port's render-command role) and the whole effect costs one integer test
// per pixel when disabled.
void setModernWaterEnabled(bool32 enabled);
void setIm3DWater(bool32 water);
// The WATER settings page, as multipliers of the shader's base recipe:
// wave steepness, scroll speed, how far the ripples distort the mirrored
// picture, the mirror's strength, the flat-sky fallback, and the sun and
// dynamic-light speculars. 1.0 everywhere is the baseline.
void setWaterParams(float32 waves, float32 speed, float32 distortion,
                    float32 reflection, float32 sheen, float32 glint,
                    float32 sparks);
// Optional wet-road puddle reflections (0.0 = off, 1.0 = full rain puddles).
void setWetRoadStrength(float32 strength);
float32 getWetRoadStrength(void);
// Scoped semantic context for GTA III CTreadable road meshes. Returns the old state.
bool32 setWetRoadDraw(bool32 active);
// Optional PCVR HDR scene colour target (R16G16B16A16_SFLOAT) with soft ACES
// filmic tonemapping and thresholded headlight/neon bloom in the post pass.
// Off by default to preserve Quest bandwidth and legacy SDR colour probes.
void setHdrBloomEnabled(bool32 enabled);
bool32 getHdrBloomEnabled(void);
void setPdaUnderlayActive(bool32 active);
// Optional directional sun shadow map (PCVR: 1024x1024 D16 hardware PCF,
// 2 cascades for nearby dynamic casters + optional 3rd cascade for buildings).
void setSunShadowsEnabled(bool32 enabled);
bool32 getSunShadowsEnabled(void);
void setSunBuildingShadowsEnabled(bool32 enabled);
bool32 getSunBuildingShadowsEnabled(void);
bool32 setSunShadowOnlyPass(bool32 enabled);
bool32 isSunShadowOnlyPass(void);
float32 getSunShadowActiveRange(void);
// Requests RAM-backed SAMPLED depth on mobile tilers (needed for SpaceWarp /
// Hi-Z when SGSR2 is off). When false on Android with SGSR2/Hi-Z off, main
// scene depth uses LAZILY_ALLOCATED tile memory (~15-30 MB VRAM savings).
void setDepthSamplingRequested(bool32 requested);
// VK_EXT_descriptor_indexing bindless texture table (4096 combined samplers).
// Active when the GPU exposes UPDATE_AFTER_BIND + PARTIALLY_BOUND + non-uniform
// sampled-image indexing; returns slot 0 (fallback white) when inactive.
bool32 isBindlessTexturesEnabled(void);
uint32 getBindlessTextureSlot(Raster *raster, uint32 filter, uint32 u, uint32 v);
// PCVR Variable Rate Shading (VK_KHR_fragment_shading_rate) radial foveation.
// level: 0 = OFF, 1 = LOW, 2 = MEDIUM, 3 = HIGH, 4 = DYNAMIC.
void setVrsFoveationLevel(int32 level);
void setVrsGazeCenter(const float32 centerNorm[2][2]);
bool32 isVrsEnabled(void);
// OpenXR Hidden-Area Visibility Mask (XR_KHR_visibility_mask) early-Z pre-pass.
void setVisibilityMask(uint32 eye, const float32 *xyPairs, uint32 vertexCount,
                       const uint32 *indices, uint32 indexCount);
void setVisibilityMaskFovTangents(const float32 tanLrtb[2][4], bool32 active);
// Culling visualizer. While active every world draw is replaced by a flat
// debug colour whose index (1 = visible, 2 = frustum-culled, 3 = occluder-
// culled, 4 = distance/LOD) the caller sets per entity with setDebugTint.
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
void setDebugVizActive(bool32 active);
void setDebugTint(uint32 index);
#else
inline void setDebugVizActive(bool32) {}
inline void setDebugTint(uint32) {}
#endif
// Game-time seconds for the ripple animation -- game time, so water freezes
// with the pause menu -- and the sun the glint reflects, world space with a
// 0-255 colour.
void setEffectsTime(float32 seconds);
void setWaterSun(const float32 directionWorld[3], float32 red, float32 green,
                 float32 blue);
// The vehicle the player currently occupies, world space, with its model
// bounding radius. Its atomics keep the panorama reflection layer only:
// from the driver's seat a screen-space lookup mostly finds the car itself,
// and the cockpit magnifies every artefact of it. The radius matters -- a
// fixed reach missed the bumper and door atomics of long vehicles, whose
// centres sit further out, and those parts kept flashing live reflections.
// Pass active = 0 on foot.
void setPlayerVehicle(const float32 position[3], float32 radius,
                      bool32 active);
// One line saying how many textures got a chain and what turned the rest
// away. Silent unless diagnostics are switched on: a player's logcat is
// not the place for it.
void reportGeneratedMips(void);
// Retail Xbox tables, interpolated by the game clock/weather. Textures remain
// owned by the startup asset collection, not the transient streaming cache.
void setNeoEffects(TexDictionary *textures, const float32 values[22], bool32 enabled);
void setNeoDroplets(float32 rain);
// Maximum sampler anisotropy for mipmapped world textures (clamped to device limits).
// Defaults to 16.0 on desktop PCVR and 4.0 on mobile tilers.
void setMaxAnisotropy(float32 maxAniso);
float32 getMaxAnisotropy(void);
// Optional FidelityFX RCAS contrast-adaptive sharpening strength in [0.0, 1.0] (0.0 = off).
void setSharpeningStrength(float32 strength);
float32 getSharpeningStrength(void);
// Scoped semantic context for rigid pedestrian parts. Returns the old state.
bool32 setPedestrianRimPass(bool32 enabled);
void setRenderDiagnostics(bool32 enabled);
// How far down the mip chain masked geometry is pushed, in half
// levels. Foliage sparkles because its mask is finer than a pixel;
// this trades that detail for stillness.
void setMaskedMipBias(uint32 halfLevels);
uint32 getMaskedMipBias(void);
bool32 renderDiagnosticsEnabled(void);
// Uploads whatever the mip worker has finished. Call once per frame
// from the thread that owns the command buffer.
void uploadFinishedMips(void);
// Joins the mip worker and drops anything still queued.
void stopGeneratedMips(void);

enum SgsrMode {
	SGSR_OFF = 0,
	// Diagnostic foundation for SGSR2. Displays per-eye camera motion
	// reconstructed from depth; it does not upscale or accumulate history.
	SGSR2_MOTION_DEBUG,
	// Native-resolution temporal stabilizer. Reprojects the preceding colour
	// frame with the same per-eye camera/object vectors used by the diagnostic
	// view. It is deliberately separate from resolution scaling and remains an
	// opt-in experiment until headset ghosting/disocclusion tests pass.
	SGSR2_TEMPORAL_STABILIZER,
	// Two complementary sub-pixel projection samples resolved across adjacent
	// raw frames. This remains isolated from the proven stabilizer and OFF.
	SGSR2_JITTERED_TAA_2X,
	// Stable resolved-history experiment. Unlike V2 it retains the temporally
	// resolved output, but deliberately applies no camera-projection jitter:
	// the four-phase version made the entire VR world visibly tremble.
	SGSR2_RESOLVED_TEMPORAL_V3,
	// Official Qualcomm SGSR2 two-fragment-pass temporal upscaler. The OpenXR
	// output remains at the requested scale while the 3D scene is rendered at
	// 80% linear resolution (125% output therefore costs roughly a 100% scene).
	SGSR2_OFFICIAL_QUALITY,
	SGSR_MODE_COUNT,
};

// Reports the active temporal startup configuration. Changing Sgsr2Mode in
// the INI requires a restart because private targets are allocated during
// DEVICEOPEN.
bool32 getSgsrStatus(uint32 *mode, uint32 *sceneWidth, uint32 *sceneHeight,
                     uint32 *outputWidth, uint32 *outputHeight);
uint32 getSceneSampleCount(void);

// Texture straight from DXT blocks (BC formats), no CPU decode. Returns nil
// when the device lacks BC support or the type is not DXT1/3/5; the caller
// falls back to software decoding.
Raster *rasterFromDXT(int32 width, int32 height, int32 dxt, bool32 hasAlpha,
                      const uint8 *blocks, uint32 size,
                      const uint32 *levelSizes, int32 txdLevels);
bool32 deviceSupportsAstc6x6(void);
bool32 deviceSupportsAstcBlock(uint32 blockDim);
Raster *rasterFromAstc(int32 width, int32 height, uint32 blockDim, bool32 hasAlpha,
                       const uint8 *blocks, uint32 size,
                       const uint32 *levelSizes, int32 levels,
                       bool32 alphaRangeValid = 0, uint8 minAlpha = 0,
                       uint8 maxAlpha = 255, bool32 alphaWeightedMips = 0);
Raster *rasterFromAstc6x6(int32 width, int32 height, bool32 hasAlpha,
                         const uint8 *blocks, uint32 size,
                         const uint32 *levelSizes, int32 levels,
                         bool32 alphaRangeValid = 0, uint8 minAlpha = 0,
                         uint8 maxAlpha = 255);
bool32 deviceSupportsBc7(void);
Raster *rasterFromBc7(int32 width, int32 height, bool32 hasAlpha,
                      const uint8 *blocks, uint32 size,
                      const uint32 *levelSizes, int32 levels,
                      bool32 alphaRangeValid = 0, uint8 minAlpha = 0,
                      uint8 maxAlpha = 255, bool32 alphaWeightedMips = 0);

// Immediate mode, implemented in vkim.cpp and wired into the device table.
void im2DRenderLine(void *vertices, int32 numVertices, int32 vert1, int32 vert2);
void im2DRenderTriangle(void *vertices, int32 numVertices, int32 vert1,
                        int32 vert2, int32 vert3);
void im2DRenderPrimitive(PrimitiveType primType, void *vertices, int32 numVertices);
void im2DRenderIndexedPrimitive(PrimitiveType primType, void *vertices,
                                int32 numVertices, void *indices, int32 numIndices);
void im3DTransform(void *vertices, int32 numVertices, Matrix *world, uint32 flags);
void im3DRenderPrimitive(PrimitiveType primType);
void im3DRenderIndexedPrimitive(PrimitiveType primType, void *indices,
                                int32 numIndices);
void im3DEnd(void);

bool32 isInitialized(void);
const char *getAdapterName(void);
bool32 waitForGpu(void);

extern Device renderdevice;

}
}
