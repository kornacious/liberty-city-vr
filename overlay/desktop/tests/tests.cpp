#include "XrMath.h"
#include "TheaterAnchor.h"
#include "VulkanPolicy.h"
#include "VulkanPlatform.h"
#include "MirrorPolicy.h"
#include "VehicleMirrorProjection.h"
#include "MatchedProfile.h"
#include "BenchmarkIdentity.h"
#include <cmath>
#include <iostream>
#include <stdexcept>

void require(bool value, const char *message) { if(!value) throw std::runtime_error(message); }
bool near(float a, float b) { return std::abs(a-b) < 0.0001f; }
static void checkVehicleMirrorProjection()
{
    const float fold[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float centre[3] = {0,0,0}, right[3] = {1,0,0}, up[3] = {0,0,1};
    const float normal[3] = {0,-1,0}, head[3] = {.20f,-.60f,.025f};
    float projection[16], reflected[3], direction[3];
    require(VehicleMirrorProjection::build(projection, reflected, direction, fold, centre,
            right, up, normal, .14f, .045f, head), "off-centre driver produces a mirror view");
    require(near(reflected[0], head[0]) && near(reflected[1], -head[1]) && near(reflected[2], head[2]),
            "virtual eye is reflected across the mirror plane");
    const auto clip = [&](int row, float x, float y, float z) {
        return projection[row]*x + projection[4+row]*y + projection[8+row]*z + projection[12+row];
    };
    const float w = clip(3, .14f, 0, .045f);
    require(near(clip(0, .14f, 0, .045f)/w, -1) && near(clip(1, .14f, 0, .045f)/w, -1),
            "mirror corners map to the texture for an off-centre driver");
    const float rear[4] = {-.60f,-1.80f,-.075f,.01f};
    const float inFrontOfMirror[4] = {0,.20f,0,.01f};
    require(VehicleMirrorProjection::sphereVisible(projection, rear) &&
            !VehicleMirrorProjection::sphereVisible(projection, inFrontOfMirror),
            "the mirror sees behind the driver and clips the virtual-eye side of the glass");
    const float distant[4] = {-8.0f,-24.0f,-1.0f,.01f};
    require(VehicleMirrorProjection::sphereVisible(projection, distant), "normal draw distance includes distant traffic");
    require(VehicleMirrorProjection::build(projection, reflected, direction, fold, centre,
            right, up, normal, .14f, .045f, head, 10) &&
            !VehicleMirrorProjection::sphereVisible(projection, distant), "mirror draw distance clips the reflected view");
    require(!VehicleMirrorProjection::build(projection, reflected, direction, fold, centre,
            right, up, normal, .14f, .045f, inFrontOfMirror), "mirror is inactive from its back");
}

int main() {
    try {
        checkVehicleMirrorProjection();
        const auto stage = reinterpret_cast<XrSpace>(uintptr_t(1));
        const auto local = reinterpret_cast<XrSpace>(uintptr_t(2));
        const auto view = reinterpret_cast<XrSpace>(uintptr_t(3));
        XrMath::TheaterAnchor anchor;
        XrView eyes[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        for(auto &eye : eyes) eye.pose.orientation.w = 1;
        const XrViewStateFlags validFlags = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
        const XrViewStateFlags tracked = validFlags | XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
        for(auto flags : {XrViewStateFlags(XR_VIEW_STATE_ORIENTATION_VALID_BIT), validFlags,
                          tracked & ~XR_VIEW_STATE_POSITION_TRACKED_BIT,
                          tracked & ~XR_VIEW_STATE_ORIENTATION_TRACKED_BIT}) {
            anchor.update(stage, eyes, flags, true);
            require(!anchor.valid && anchor.layerSpace(view) == view &&
                    near(anchor.layerPose().position.y, 0) && near(anchor.layerPose().position.z, -2),
                    "startup without full tracking stays eye-level in VIEW space");
        }
        anchor.update(stage, eyes, tracked, false);
        require(!anchor.valid, "unfocused startup must not latch a provisional pose");
        eyes[0].pose.position = {0.968f, 1.7f, 3};
        eyes[1].pose.position = {1.032f, 1.7f, 3};
        anchor.update(stage, eyes, tracked, true);
        require(anchor.valid && anchor.layerSpace(view) == stage &&
                near(anchor.pose.position.x, 1) && near(anchor.pose.position.y, 1.7f) && near(anchor.pose.position.z, 1),
                "tracking arrival anchors startup menu at stereo eye height two metres ahead");
        for(auto &eye : eyes) eye.pose.position.y = 1.2f;
        anchor.update(stage, eyes, tracked, true);
        anchor.update(stage, eyes, validFlags, false);
        require(near(anchor.pose.position.y, 1.7f), "latched menu stays room-fixed through movement and tracking loss");
        anchor.update(local, eyes, validFlags, true);
        require(!anchor.valid && anchor.layerSpace(view) == view, "space change discards incompatible room anchor");
        anchor.update(local, eyes, tracked, true);
        require(anchor.valid && anchor.space == local && near(anchor.pose.position.y, 1.2f), "new space anchors once tracked");
        anchor = {};
        for(auto &eye : eyes) {
            eye.pose.position.y = 1.8f;
            eye.pose.orientation = {0, std::sin(0.4f), 0, std::cos(0.4f)};
        }
        anchor.update(stage, eyes, tracked, true);
        require(near(anchor.pose.position.y, 1.8f) && near(anchor.pose.position.x, 1 - 2*std::sin(0.8f)) &&
                near(anchor.pose.position.z, 3 - 2*std::cos(0.8f)), "menu reentry resets eye height and yaw");
        for(bool menu : {false,true}) for(bool detailed : {false,true}) for(bool diagnostics : {false,true})
            require(Desktop::ShowGameOverlay(menu,detailed,diagnostics) ==
                    !(detailed && diagnostics && !menu),
                    "Only duplicate detailed stats are suppressed; menus and other stats remain visible");
        MatchedProfile::Values profile{{"schema",1},{"quest3",1},{"width",1872},{"height",2016},{"scale",100},{"hz",72},
            {"anisotropy",1},{"atomics",1},{"bc",0},{"astc",1},{"etc2",1},{"max_anisotropy",16},
            {"setting_MsaaSamples",4},{"setting_RenderScalePercent",100}};
        for(int eye=0;eye<2;++eye) {
            const auto prefix="eye"+std::to_string(eye)+"_";
            for(const char *part:{"px","py","pz","qx","qy","qz"}) profile[prefix+part]=0;
            profile[prefix+"px"]=eye?.032:-.032;profile[prefix+"qw"]=1;
            profile[prefix+"left"]=-.8;profile[prefix+"right"]=.8;profile[prefix+"up"]=.9;profile[prefix+"down"]=-.9;
        }
        auto parsed=[&](const std::string &text){std::istringstream input(text);return MatchedProfile::Parse(input);};
        const auto valid=MatchedProfile::Text(profile);
        require(parsed(valid)==profile,"Quest profile round trip");
        for(const auto &bad:{valid+"width=1000\n",valid+"personal_device=123\n",std::string("schema=nan\n")}) {
            bool failed=false;try { parsed(bad); } catch(...) { failed=true; } require(failed,"invalid/private profile rejected");
        }
        auto invalid=profile;invalid["eye0_qw"]=0;
        bool failed=false;try { parsed(MatchedProfile::Text(invalid)); } catch(...) { failed=true; }
        require(failed,"invalid profile stereo rejected");
        MatchedProfile::requested=profile;MatchedProfile::active=true;
        require(MatchedProfile::Read("VR","MsaaSamples",1)==4,"profile overrides settings in memory");
        require(!MatchedProfile::Write("VR","MsaaSamples","2") && MatchedProfile::dirty,"profile changes invalidate matching and never persist");
        MatchedProfile::active=false;MatchedProfile::dirty=false;MatchedProfile::captured.clear();
        require(BenchmarkIdentity::Hex(MatchedProfile::Hash("hello"))=="a430d84680aabd0b","stable workload fingerprint known vector");
        auto square=Desktop::FitPicture(2496,2688,1920,1080,Desktop::Framing::Square);
        require(square.width==1080 && square.height==1080 && square.x==420 && square.y==0,"square preview letterboxing");
        auto small=Desktop::FitPicture(640,480,1920,1080,Desktop::Framing::Cropped);
        require(small.width==640 && small.height==360 && small.x==640 && small.y==360,"preview never upscales");
        auto crop=Desktop::FitPicture(2496,2688,1920,1080,Desktop::Framing::Cropped);
        require(crop.width==1920 && crop.height==1080 && crop.dv<1 && crop.du==1,"crop covers larger target");
        require(Desktop::FitPicture(1,1,0,0,Desktop::Framing::Square).width==0,"minimized mirror");
        auto theater=Desktop::FitTheater(1872,2016,960,960,16.f/9,Desktop::Framing::Square);
        require(theater.width==960 && theater.height==540 && theater.y==210 && theater.du==1,"theater menus retain aspect and complete contents");
        require(Desktop::Deadzone(100,7849)==0 && Desktop::Deadzone(-32768,7849)==-1,"desktop gamepad deadzone and saturation");
        XrPosef pose{{0, std::sin(0.4f), 0, std::cos(0.4f)}, {1,2,-3}};
        auto inverse = XrMath::multiply(XrMath::viewFromPose(pose), XrMath::worldFromPose(pose));
        for(int i = 0; i < 16; ++i) require(near(inverse.m[i], i%5 == 0 ? 1.0f : 0.0f), "pose/view inverse");
        XrFovf fov{-0.6f,0.9f,0.8f,-0.7f};
        auto projection = XrMath::projectionFromFov(fov, 0.1f, 100.0f);
        auto clip = [&](float x, float y, float z, int component) {
            return (projection.m[component]*x + projection.m[4+component]*y + projection.m[8+component]*z + projection.m[12+component]) / -z;
        };
        require(near(clip(std::tan(fov.angleLeft),0,-1,0),-1), "left FOV edge");
        require(near(clip(std::tan(fov.angleRight),0,-1,0),1), "right FOV edge");
        require(near(clip(0,std::tan(fov.angleUp),-1,1),-1), "Vulkan Y flip");
        require(near(clip(0,std::tan(fov.angleDown),-1,1),1), "bottom FOV edge");
        require(near(clip(0,0,-0.1f,2),0) && near(clip(0,0,-100,2),1), "Vulkan depth range");
        projection = XrMath::projectionFromFov(fov,0.1f,0);
        require(near(projection.m[10],-1) && near(projection.m[14],-0.1f), "infinite far plane");
        require(XrVulkanPolicy::supportsVulkan11(XR_MAKE_VERSION(1,0,0),XR_MAKE_VERSION(1,3,0),VK_API_VERSION_1_1), "API negotiation");
        require(!XrVulkanPolicy::supportsVulkan11(XR_MAKE_VERSION(1,2,0),XR_MAKE_VERSION(1,3,0),VK_API_VERSION_1_1), "runtime minimum");
        require(!XrVulkanPolicy::supportsVulkan11(XR_MAKE_VERSION(1,0,0),XR_MAKE_VERSION(1,0,0),VK_API_VERSION_1_1), "runtime maximum");
        require(!XrVulkanPolicy::supportsVulkan11(XR_MAKE_VERSION(1,0,0),XR_MAKE_VERSION(1,3,0),VK_API_VERSION_1_0), "device version");
        VkQueueFamilyProperties queues[3]{}; queues[0].queueFlags=VK_QUEUE_GRAPHICS_BIT;
        queues[1].queueFlags=VK_QUEUE_TRANSFER_BIT; queues[1].queueCount=1;
        queues[2].queueFlags=VK_QUEUE_GRAPHICS_BIT; queues[2].queueCount=1;
        require(XrVulkanPolicy::graphicsQueue(queues,3)==2, "nonempty graphics queue");
        require(XrVulkanPolicy::graphicsQueue(queues,2)==UINT32_MAX, "missing graphics queue");
        VkPhysicalDeviceFeatures available{}; available.textureCompressionBC=VK_TRUE;
        auto features=XrVulkanPolicy::optionalFeatures(available);
        require(features.textureCompressionBC && !features.textureCompressionASTC_LDR && !features.samplerAnisotropy,
                "desktop must not require unsupported Quest features");
        auto start=VulkanPlatform::microseconds();
        require(VulkanPlatform::microseconds()>=start, "monotonic renderer timer");
        std::cout << "PCVR core checks passed.\n"; return 0;
    } catch(const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
