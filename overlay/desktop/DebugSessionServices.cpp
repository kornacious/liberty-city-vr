// The shared game requests session capabilities through this interface. A
// desktop observation session has no XR tracking, haptics or runtime metrics.
// This translation unit deliberately has no OpenXR loader calls or linkage.
#include "xr_vulkan_session.h"
#include "DebugVulkan.h"
namespace RenderDebug {xrvk::GraphicsContext sessionGraphics{};long long sessionTime=0;}
namespace xrvk {
bool create(android_app*){return false;}void destroy(){}bool pollEvents(){return true;}
void triggerHaptic(int,float,float,float){}bool isLocalizedHapticSupported(){return false;}void triggerLocalizedHaptic(int,int,float,float,float){}bool isHapticPcmSupported(){return false;}void triggerHapticPcm(int,const float*,unsigned int,float,bool){}void setPreferredDisplayRefreshRate(float){}int getSupportedDisplayRefreshRates(float*,int){return 0;}
void setPerformanceMode(int){}int getPerformanceMode(){return PERFORMANCE_MODE_AUTO;}void setGpuPerformanceMode(int){}int getGpuPerformanceMode(){return PERFORMANCE_MODE_AUTO;}int getActiveGpuPerformanceMode(){return -1;}bool isPerformanceModeSupported(){return false;}bool isPerformanceBoostBlocked(){return false;}int getActivePerformanceMode(){return -1;}
void setFoveationLevel(int){}int getFoveationLevel(){return FOVEATION_LEVEL_OFF;}bool isFoveationSupported(){return false;}VkImageView getCurrentFoveationView(){return VK_NULL_HANDLE;}
bool isEyeTrackedFoveationSupported(){return false;}void setEyeTrackedFoveationEnabled(bool){}bool getEyeTrackedFoveationEnabled(){return false;}bool getEyeTrackedFoveationCenter(float[2][2]){return false;}
bool isUserPresent(){return true;}bool isSessionFocused(){return true;}
void setLateLatchEnabled(bool){}bool getLateLatchEnabled(){return false;}bool queryLateLatchPose(float[2][16],float[16],float[3]){return false;}
void setDynamicResolutionEnabled(bool){}bool getDynamicResolutionEnabled(){return false;}float getDynamicResolutionScale(){return 1.0f;}void getActiveRenderExtent(unsigned int *w,unsigned int *h){if(w)*w=RenderDebug::sessionGraphics.width;if(h)*h=RenderDebug::sessionGraphics.height;}void feedGpuFrameTimeForDrs(float){}
void setPdaCompositorLayerEnabled(bool){}bool getPdaCompositorLayerEnabled(){return false;}bool isPdaCompositorLayerSupported(){return false;}void setPdaCompositorQuad(const unsigned char*,int,int,const float[3],const float[4],float,float){}void clearPdaCompositorQuad(){}
void setCompositorSharpeningMode(int){}int getCompositorSharpeningMode(){return COMPOSITOR_SHARPENING_OFF;}bool isCompositorSharpeningSupported(){return false;}
void setCurvedTheaterEnabled(bool){}bool getCurvedTheaterEnabled(){return false;}bool isCurvedTheaterSupported(){return false;}
void setVisibilityMaskEnabled(bool){}bool getVisibilityMaskEnabled(){return false;}bool isVisibilityMaskSupported(){return false;}bool getVisibilityMask(int,const float**,unsigned int*,const unsigned int**,unsigned int*,unsigned int*){return false;}void getCurrentEyeFovTangents(float out[2][4]){if(out)for(int i=0;i<2;++i){out[i][0]=-1;out[i][1]=1;out[i][2]=1;out[i][3]=-1;}}
void setDepthLayerEnabled(bool){}bool getDepthLayerEnabled(){return false;}bool isDepthLayerSupported(){return false;}bool getCurrentDepthLayerTarget(VkImageView*,unsigned int*,unsigned int*,VkFormat*,VkImage*,bool*){return false;}void notifyDepthLayerRecorded(bool){}
void setSpaceWarpEnabled(bool){}bool getSpaceWarpEnabled(){return false;}bool isSpaceWarpSupported(){return false;}bool getCurrentSpaceWarpTargets(VkImageView*,VkImageView*,unsigned int*,unsigned int*,VkFormat*){return false;}void notifySpaceWarpRecorded(bool,bool,const float[3],const float[4]){}
void setInputContext(int){}int getInputContext(){return INPUT_CONTEXT_ON_FOOT;}
void setHandTrackingInputEnabled(bool){}bool getHandTrackingInputEnabled(){return false;}
bool shouldRender(){return true;}bool hasTrackedGameplayHeadPose(){return false;}void renderFrame(){}
bool getContext(GraphicsContext *out){if(!out)return false;*out=RenderDebug::sessionGraphics;return out->device!=VK_NULL_HANDLE;}
bool writeQuestProfile(const char*){return false;}
bool getRenderScaleStatus(RenderScaleStatus *out){if(!out)return false;*out={};out->requestedPercent=out->selectedPresetPercent=100;out->effectivePercent=100;out->actualWidth=out->recommendedWidth=RenderDebug::sessionGraphics.width;out->actualHeight=out->recommendedHeight=RenderDebug::sessionGraphics.height;return true;}
const char *getRenderScaleFallbackReasonName(int){return "unavailable (desktop viewer)";}void confirmRenderScaleRendererReady(){}
void getInput(ControllerInput *out){if(out)*out={};}const char *getActiveInteractionProfilePath(){return "";}void setFrameRenderer(FrameRenderer){}void setTheaterMode(bool){}bool isReplayForwardViewActive(){return false;}long long getPredictedDisplayTimeNs(){return RenderDebug::sessionTime;}
void setDebugOverlay(const unsigned char*,int,int,const unsigned char*){}void setPerformanceMetricsEnabled(bool){}bool getPerformanceMetrics(PerformanceMetrics *out){if(out)*out={};return false;}
}
