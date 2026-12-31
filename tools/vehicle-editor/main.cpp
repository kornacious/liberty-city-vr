#include "EditorState.h"
#include "PcvrStartup.h"
#include "VulkanPolicy.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

rw::EngineOpenParams engineOpenParams{};
rw::World *world = nullptr;
rw::Camera *camera = nullptr;
int nodeOffset = 0;
rw::Clump *clump = nullptr;
std::vector<rw::Clump *> wheelClumps;
std::vector<rw::TexDictionary *> dictionaries;
rw::TexDictionary *genericDictionaries[3] = {};
std::string genericHashes[3];
Assets assets;
Legacy legacy, radioLegacy, radioDefaults;
Store store;
Pack *editing = &store.personal;
int layer = 0, set = 0, selected = -1, element = 0, operation = 0;
int mirrorPick = -1, mirrorPickModel = -1, mirrorPickSet = -1;
int transferTarget = 0;
char pcvrData[1024] = "", pcvrUser[1024] = "";
bool importSharedTemplate = false;
Vec seat, eye;
bool cameraInitialized = false, autoResetCamera = false, vsync = true, invertX = false,
     invertY = false;
int fpsLimit = 0;
bool speedometerAnalog = false, speedometerMetric = false;
float speedometerPreviewKmh = 77.f;
fs::path preferencesPath;
std::string imguiSettingsPath, preferencesError, savedPreferences, observedPreferences;
bool preferencesWritable = true;
std::chrono::steady_clock::time_point preferencesChangedAt = std::chrono::steady_clock::now();
float panSensitivity = 1.f, rotationSensitivity = .5f;
float background[3] = {37.f / 255, 43.f / 255, 53.f / 255};
float yaw = 0, pitch = 0, fov = 80, steering = 0, eyeAboveSeat = 0.68f;
bool extras[6] = {}, dirty = false, showHud = true, showWheel = true, orbit = false,
     closeRequested = false;
char gamePath[1024] = "", workPath[1024] = "", search[128] = "", adbPath[1024] = "adb";
fs::path targetWorkspace(int target) {
    return target ? fs::path(workPath) / "targets" / "pcvr" : fs::path(workPath);
}
#ifdef _WIN32
char managerPath[1024] = "LibertyCli.exe";
#else
char managerPath[1024] = "LibertyCli";
#endif
char importPath[1024] = "";
std::string message, fingerprintNow;
std::string deviceOutput;
bool showDeviceOutput = false, effectivePreview = true, liveSync = false, taskIsLive = false;
std::string liveObserved, liveSent, liveStatus = "Disabled";
std::chrono::steady_clock::time_point liveChangedAt = std::chrono::steady_clock::now();
std::map<std::string, std::string> reviews;
std::set<std::string> staleReviews;
std::set<std::string> selection;
History history;
Values clipboard;
std::future<std::string> deviceTask;
int deviceIndex = 0, conflictPreference = 0;
int smokeFrames = 0, smokeCount = 0;
bool smokeOk = true;
bool modelTextures = false;
bool modelWheels = true;
bool smokeAll = false;
int smokeIndex = 0, smokeFailures = 0;
int viewportWidth = 1440, viewportHeight = 1000;
bool editorQuit = false;
float gizmoView[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
float gizmoProj[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
fs::path editorExecutableFolder;

fs::path resolveEditorPath(const char *rawPath) {
    if (!rawPath || !*rawPath)
        return {};
    const fs::path p = fs::u8path(rawPath);
    if (p.is_absolute())
        return p.lexically_normal();
    if (!editorExecutableFolder.empty()) {
        const fs::path relToExe = (editorExecutableFolder / p).lexically_normal();
        std::error_code ec;
        if (fs::exists(relToExe, ec) && !ec)
            return relToExe;
        if (!fs::exists(p, ec))
            return relToExe;
    }
    return fs::absolute(p).lexically_normal();
}

static std::string toPreferredRelativePath(const fs::path &target, const fs::path &base) {
    std::error_code ec;
    const fs::path rel = fs::relative(target, base, ec);
    const fs::path chosen = (!ec && !rel.empty()) ? rel.lexically_normal() : target.lexically_normal();
    std::string text = chosen.generic_u8string();
    return text;
}

Preferences capturePreferences() {
    Preferences p;
    p.paths["GameFolder"] = gamePath;
    p.paths["WorkspaceFolder"] = workPath;
    p.paths["Manager"] = managerPath;
    p.paths["ADB"] = adbPath;
    p.paths["PCVRData"] = pcvrData;
    p.paths["PCVRUser"] = pcvrUser;
    p.set("TransferTarget", transferTarget);
    for (auto key : {"WorkspaceFolder", "PCVRData", "PCVRUser"})
        if (!p.paths[key].empty()) {
            std::error_code error;
            auto path = fs::absolute(fs::u8path(p.paths[key]), error);
            if (!error)
                p.paths[key] = path.lexically_normal().string();
        }
    p.set("EffectivePreview", effectivePreview);
    p.set("AutoResetCamera", autoResetCamera);
    p.set("Orbit", orbit);
    p.set("VSync", vsync);
    p.set("FPSLimit", fpsLimit);
    p.set("InvertX", invertX);
    p.set("InvertY", invertY);
    p.set("PanSensitivity", panSensitivity);
    p.set("RotationSensitivity", rotationSensitivity);
    p.set("FieldOfView", fov);
    p.set("EyeAboveSeat", eyeAboveSeat);
    p.set("BackgroundR", background[0]);
    p.set("BackgroundG", background[1]);
    p.set("BackgroundB", background[2]);
    p.set("PreviewHUD", showHud);
    p.set("PreviewWheel", showWheel);
    p.set("Modelset", set);
    p.set("EditLayer", layer);
    p.set("Element", element);
    p.set("SpeedometerAnalog", speedometerAnalog);
    p.set("SpeedometerMetric", speedometerMetric);
    p.set("SpeedometerPreviewKmh", speedometerPreviewKmh);
    p.set("Gizmo", operation);
    p.set("CameraInitialized", cameraInitialized);
    p.set("CameraX", eye.x);
    p.set("CameraY", eye.y);
    p.set("CameraZ", eye.z);
    p.set("CameraYaw", yaw);
    p.set("CameraPitch", pitch);
    return p;
}

void applyPreferences(const Preferences &p) {
    transferTarget = (int)p.get("TransferTarget");
    std::snprintf(pcvrData, sizeof(pcvrData), "%s", p.paths.at("PCVRData").c_str());
    std::snprintf(pcvrUser, sizeof(pcvrUser), "%s", p.paths.at("PCVRUser").c_str());
    if (!p.paths.at("GameFolder").empty())
        std::snprintf(gamePath, sizeof(gamePath), "%s", p.paths.at("GameFolder").c_str());
    if (!p.paths.at("WorkspaceFolder").empty())
        std::snprintf(workPath, sizeof(workPath), "%s", p.paths.at("WorkspaceFolder").c_str());
    if (!p.paths.at("Manager").empty())
        std::snprintf(managerPath, sizeof(managerPath), "%s", p.paths.at("Manager").c_str());
    if (!p.paths.at("ADB").empty())
        std::snprintf(adbPath, sizeof(adbPath), "%s", p.paths.at("ADB").c_str());
    effectivePreview = (bool)p.get("EffectivePreview");
    autoResetCamera = (bool)p.get("AutoResetCamera");
    orbit = (bool)p.get("Orbit");
    vsync = (bool)p.get("VSync");
    fpsLimit = (int)p.get("FPSLimit");
    invertX = (bool)p.get("InvertX");
    invertY = (bool)p.get("InvertY");
    panSensitivity = (float)p.get("PanSensitivity");
    rotationSensitivity = (float)p.get("RotationSensitivity");
    fov = (float)p.get("FieldOfView");
    eyeAboveSeat = (float)p.get("EyeAboveSeat");
    background[0] = (float)p.get("BackgroundR");
    background[1] = (float)p.get("BackgroundG");
    background[2] = (float)p.get("BackgroundB");
    showHud = (bool)p.get("PreviewHUD");
    showWheel = (bool)p.get("PreviewWheel");
    set = editor::canonicalModelSet((int)p.get("Modelset"));
    layer = (int)p.get("EditLayer");
    element = (int)p.get("Element");
    speedometerAnalog = p.get("SpeedometerAnalog") != 0;
    speedometerMetric = p.get("SpeedometerMetric") != 0;
    speedometerPreviewKmh = p.get("SpeedometerPreviewKmh");
    operation = (int)p.get("Gizmo");
    cameraInitialized = (bool)p.get("CameraInitialized");
    eye.x = (float)p.get("CameraX");
    eye.y = (float)p.get("CameraY");
    eye.z = (float)p.get("CameraZ");
    yaw = (float)p.get("CameraYaw");
    pitch = (float)p.get("CameraPitch");
    editing = layer ? &store.templates : &store.personal;
}

void savePreferences(bool force) {
    if (smokeFrames || preferencesPath.empty() || (!preferencesWritable && !force))
        return;
    auto p = capturePreferences();
    auto text = p.text();
    auto now = std::chrono::steady_clock::now();
    if (text != observedPreferences) {
        observedPreferences = text;
        preferencesChangedAt = now;
    }
    if (text == savedPreferences ||
        (!force && now - preferencesChangedAt < std::chrono::milliseconds(500)))
        return;
    if (p.save(preferencesPath, preferencesError)) {
        savedPreferences = text;
        preferencesWritable = true;
    } else
        preferencesWritable = false;
}

namespace {

void vkCheck(VkResult result, const char *what) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(what) + " (Vulkan " + std::to_string(result) + ")");
}

struct EditorVulkan {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamilyIndex = 0;
    VkPhysicalDeviceFeatures enabledFeatures{};
    float maxSamplerAnisotropy = 1.0f;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    uint32_t width = 1440;
    uint32_t height = 1000;
    VkFormat colourFormat = VK_FORMAT_R8G8B8A8_UNORM;

    void open(uint32_t w, uint32_t h) {
        width = w;
        height = h;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Liberty City VR Vehicle Placement Editor";
        app.apiVersion = VK_API_VERSION_1_1;
        unsigned extCount = 0;
        const char *const *extensions = Desktop::VulkanExtensions(extCount);
        VkInstanceCreateInfo instInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instInfo.pApplicationInfo = &app;
        instInfo.enabledExtensionCount = extCount;
        instInfo.ppEnabledExtensionNames = extensions;
        vkCheck(vkCreateInstance(&instInfo, nullptr, &instance), "Create desktop Vulkan instance");

        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window *>(Desktop::WindowHandle()), instance, nullptr, &surface))
            throw std::runtime_error("Create desktop Vulkan surface failed.");

        try {
            uint32_t devCount = 0;
            vkCheck(vkEnumeratePhysicalDevices(instance, &devCount, nullptr), "Enumerate GPUs");
            std::vector<VkPhysicalDevice> devices(devCount);
            vkCheck(vkEnumeratePhysicalDevices(instance, &devCount, devices.data()), "Enumerate GPUs");

            int bestScore = -1;
            for (auto dev : devices) {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(dev, &props);
                if (props.apiVersion < VK_API_VERSION_1_1)
                    continue;
                uint32_t qCount = 0;
                vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, nullptr);
                std::vector<VkQueueFamilyProperties> families(qCount);
                vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, families.data());
                VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
                vkGetPhysicalDeviceFeatures2(dev, &features);
                for (uint32_t i = 0; i < qCount; ++i) {
                    VkBool32 present = VK_FALSE;
                    vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, surface, &present);
                    const int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
                    if (present && (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && score > bestScore) {
                        bestScore = score;
                        physicalDevice = dev;
                        queueFamilyIndex = i;
                        enabledFeatures = XrVulkanPolicy::optionalFeatures(features.features);
                        maxSamplerAnisotropy = props.limits.maxSamplerAnisotropy;
                    }
                }
            }
            if (physicalDevice == VK_NULL_HANDLE)
                throw std::runtime_error("No Vulkan 1.1 GPU supports desktop presentation.");

            const float priority = 1.0f;
            VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queueInfo.queueFamilyIndex = queueFamilyIndex;
            queueInfo.queueCount = 1;
            queueInfo.pQueuePriorities = &priority;

            const char *swapchainExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
            VkDeviceCreateInfo devInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            devInfo.queueCreateInfoCount = 1;
            devInfo.pQueueCreateInfos = &queueInfo;
            devInfo.pEnabledFeatures = &enabledFeatures;
            devInfo.enabledExtensionCount = 1;
            devInfo.ppEnabledExtensionNames = &swapchainExt;
            vkCheck(vkCreateDevice(physicalDevice, &devInfo, nullptr, &device), "Create desktop Vulkan device");
            vkGetDeviceQueue(device, queueFamilyIndex, 0, &queue);

            VkImageCreateInfo target{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            target.imageType = VK_IMAGE_TYPE_2D;
            target.format = colourFormat;
            target.extent = {width, height, 1};
            target.mipLevels = 1;
            target.arrayLayers = 1;
            target.samples = VK_SAMPLE_COUNT_1_BIT;
            target.tiling = VK_IMAGE_TILING_OPTIMAL;
            target.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            vkCheck(vkCreateImage(device, &target, nullptr, &image), "Create editor render target");

            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(device, image, &req);
            VkPhysicalDeviceMemoryProperties memProps{};
            vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProps);
            uint32_t memType = UINT32_MAX;
            for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
                if ((req.memoryTypeBits & (1u << i)) &&
                    (memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
                    memType = i;
                    break;
                }
            }
            if (memType == UINT32_MAX)
                throw std::runtime_error("No device-local memory for editor render target.");

            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            alloc.allocationSize = req.size;
            alloc.memoryTypeIndex = memType;
            vkCheck(vkAllocateMemory(device, &alloc, nullptr, &memory), "Allocate editor render target");
            vkCheck(vkBindImageMemory(device, image, memory, 0), "Bind editor render target");

            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            viewInfo.format = colourFormat;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCheck(vkCreateImageView(device, &viewInfo, nullptr, &view), "Create editor target view");
        } catch (...) {
            vkDestroySurfaceKHR(instance, surface, nullptr);
            throw;
        }
        vkDestroySurfaceKHR(instance, surface, nullptr);

        if (!Desktop::InitializeGpu(instance, physicalDevice, device, queue, queueFamilyIndex))
            throw std::runtime_error("Initialize desktop presentation failed.");
    }

    void close() {
        if (device) {
            vkDeviceWaitIdle(device);
            Desktop::ShutdownGpu();
            if (view) vkDestroyImageView(device, view, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (memory) vkFreeMemory(device, memory, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance)
            vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
        physicalDevice = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE;
        queue = VK_NULL_HANDLE;
        image = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
        view = VK_NULL_HANDLE;
    }
};

fs::path executablePath(const char *argv0) {
#ifdef _WIN32
    wchar_t module[32768];
    DWORD length = GetModuleFileNameW(nullptr, module, 32768);
    if (length && length < 32768)
        return fs::path(std::wstring(module, length));
#else
    std::error_code ec;
    auto module = fs::read_symlink("/proc/self/exe", ec);
    if (!ec)
        return module;
#endif
    return fs::absolute(fs::u8path(argv0 ? argv0 : ""));
}

void printHelp() {
    std::cout <<
        "Liberty City VR — Vehicle Placement Editor (Vulkan / SDL3 via libertyvr-common)\n"
        "Usage: liberty-vehicle-editor [options]\n"
        "  --help                   Show this help and exit\n"
        "  --game DIR               Prepared GTA III / PCVR game data folder\n"
        "  --workspace DIR          Placement workspace folder\n"
        "  --target <quest|pcvr>    Transfer target (default: quest)\n"
        "  --pcvr-data DIR          PCVR data directory for live sync/transfer\n"
        "  --pcvr-user DIR          PCVR user directory for live sync/transfer\n"
        "  --smoke N                Render N frames then exit with validation status\n"
        "  --smoke-all              Validate every supported vehicle model then exit\n";
}

} // namespace

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            printHelp();
            return 0;
        }
    }

    auto executable = executablePath(argc > 0 ? argv[0] : "");
    auto executableFolder = executable.parent_path();
    editorExecutableFolder = executableFolder;
    preferencesPath = executableFolder / "vehicle-editor.ini";
    imguiSettingsPath = (executableFolder / "vehicle-editor-ui.ini").string();

    // Default GTA III folder to the PCVR data/variants directory via a relative path
    // (derived from pcvr-paths.ini beside the executable, or standard relative layouts).
    auto applyDefaultGamePaths = [&]() {
        try {
            std::string defaultData, defaultUser;
            pcvrstartup::Defaults(executableFolder, defaultData, defaultUser);
            if (!defaultData.empty()) {
                const fs::path variantsAbs = (fs::u8path(defaultData) / "variants").lexically_normal();
                if (!*gamePath) {
                    const std::string rel = toPreferredRelativePath(variantsAbs, executableFolder);
                    std::snprintf(gamePath, sizeof(gamePath), "%s", rel.c_str());
                }
                if (!*pcvrData)
                    std::snprintf(pcvrData, sizeof(pcvrData), "%s", defaultData.c_str());
            }
            if (!defaultUser.empty() && !*pcvrUser)
                std::snprintf(pcvrUser, sizeof(pcvrUser), "%s", defaultUser.c_str());
        } catch (const std::exception &) {
        }
        if (!*gamePath) {
            for (const char *candidate : {"../../data/variants", "../data/variants"}) {
                std::error_code ec;
                if (fs::is_directory(executableFolder / candidate, ec) && !ec) {
                    std::snprintf(gamePath, sizeof(gamePath), "%s", candidate);
                    break;
                }
            }
        }
    };
    applyDefaultGamePaths();
#ifdef _WIN32
    auto portableCli = executableFolder / "manager" / "LibertyCli.exe";
    auto portableManager = executableFolder / "manager" / "LibertyManager.exe";
#else
    auto portableCli = executableFolder / "manager" / "LibertyCli";
    auto portableManager = executableFolder / "manager" / "LibertyManager";
#endif
    if (fs::exists(portableCli))
        std::snprintf(managerPath, sizeof(managerPath), "%s", portableCli.string().c_str());
    else if (fs::exists(portableManager))
        std::snprintf(managerPath, sizeof(managerPath), "%s", portableManager.string().c_str());
    std::snprintf(workPath, sizeof(workPath), "%s",
                  (executableFolder / "workspace").string().c_str());
    for (const char *variable : {"ANDROID_HOME", "ANDROID_SDK_ROOT"}) {
        const char *sdk = std::getenv(variable);
        if (!sdk || !*sdk)
            continue;
#ifdef _WIN32
        auto adb = fs::path(sdk) / "platform-tools" / "adb.exe";
#else
        auto adb = fs::path(sdk) / "platform-tools" / "adb";
#endif
        if (fs::exists(adb)) {
            std::snprintf(adbPath, sizeof(adbPath), "%s", adb.string().c_str());
            break;
        }
    }
#ifdef _WIN32
    if (std::string(adbPath) == "adb" &&
        fs::exists("C:/LCVRBuild/.android-sdk/platform-tools/adb.exe"))
        std::snprintf(adbPath, sizeof(adbPath), "%s",
                      "C:/LCVRBuild/.android-sdk/platform-tools/adb.exe");
#endif
    if (fs::exists(preferencesPath)) {
        Preferences p;
        if (p.load(preferencesPath, preferencesError)) {
            applyPreferences(p);
            savedPreferences = p.text();
        } else {
            preferencesWritable = false;
        }
    }
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--game" && i + 1 < argc)
            std::snprintf(gamePath, sizeof(gamePath), "%s", argv[++i]);
        else if (a == "--workspace" && i + 1 < argc)
            std::snprintf(workPath, sizeof(workPath), "%s", argv[++i]);
        else if (a == "--target" && i + 1 < argc)
            transferTarget = std::string(argv[++i]) == "pcvr" ? 1 : 0;
        else if (a == "--pcvr-data" && i + 1 < argc)
            std::snprintf(pcvrData, sizeof(pcvrData), "%s", argv[++i]);
        else if (a == "--pcvr-user" && i + 1 < argc)
            std::snprintf(pcvrUser, sizeof(pcvrUser), "%s", argv[++i]);
        else if (a == "--smoke" && i + 1 < argc)
            smokeFrames = std::atoi(argv[++i]);
        else if (a == "--smoke-all") {
            smokeAll = true;
            smokeFrames = 1;
        }
    }

    EditorVulkan gpu;
    bool rwStarted = false;
    bool rwOpened = false;
    bool rwInitialized = false;
    bool desktopOpened = false;
    rw::Light *ambientLight = nullptr;
    rw::Light *dirLight = nullptr;

    try {
        if (!Desktop::Open(executableFolder.string()))
            throw std::runtime_error("Failed to open desktop SDL window.");
        desktopOpened = true;

        auto &opts = Desktop::Settings();
        opts.panel = true;
        opts.statistics = false;
        opts.capture = false;
        opts.fitSource = false;
        opts.vsync = vsync;
        opts.sideBySide = false;

        SDL_Window *win = static_cast<SDL_Window *>(Desktop::WindowHandle());
        SDL_SetWindowTitle(win, "Liberty City VR - Vehicle Placement Editor");
        SDL_SetWindowResizable(win, true);
        SDL_SetWindowSize(win, viewportWidth, viewportHeight);

        gpu.open((uint32_t)viewportWidth, (uint32_t)viewportHeight);

        if (!rw::Engine::init())
            throw std::runtime_error("rw::Engine::init() failed.");
        rwInitialized = true;

        rw::registerMeshPlugin();
        rw::registerNativeDataPlugin();
        rw::registerAtomicRightsPlugin();
        rw::registerMaterialRightsPlugin();
        rw::xbox::registerVertexFormatPlugin();
        rw::registerSkinPlugin();
        rw::registerHAnimPlugin();
        rw::registerMatFXPlugin();
        rw::registerUVAnimPlugin();
        rw::registerUserDataPlugin();
        rw::ps2::registerADCPlugin();
        nodeOffset = rw::Frame::registerPlugin(64, 0x0253F2FE, nodeCtor, nullptr, nodeCopy);
        rw::Frame::registerPluginStream(0x0253F2FE, nodeRead, nullptr, nullptr);

        engineOpenParams = {};
        engineOpenParams.instance = gpu.instance;
        engineOpenParams.physicalDevice = gpu.physicalDevice;
        engineOpenParams.device = gpu.device;
        engineOpenParams.fragmentStoresAndAtomicsEnabled = gpu.enabledFeatures.fragmentStoresAndAtomics;
        engineOpenParams.hasEnabledFeatures = 1;
        engineOpenParams.enabledFeatures = gpu.enabledFeatures;
        engineOpenParams.maxSamplerAnisotropy = gpu.maxSamplerAnisotropy;
        engineOpenParams.queueFamilyIndex = gpu.queueFamilyIndex;
        engineOpenParams.queue = gpu.queue;
        engineOpenParams.width = gpu.width;
        engineOpenParams.height = gpu.height;
        engineOpenParams.renderScaleEffectivePercent = 100.0f;
        engineOpenParams.viewCount = 1;
        engineOpenParams.colourFormat = gpu.colourFormat;

        if (!rw::Engine::open(&engineOpenParams))
            throw std::runtime_error("rw::Engine::open() failed.");
        rwOpened = true;
        if (!rw::Engine::start())
            throw std::runtime_error("rw::Engine::start() failed.");
        rwStarted = true;

        world = rw::World::create();
        camera = rw::Camera::create();
        camera->setFrame(rw::Frame::create());
        camera->frameBuffer = rw::Raster::create((int)gpu.width, (int)gpu.height, 0, rw::Raster::CAMERA);
        camera->zBuffer = rw::Raster::create((int)gpu.width, (int)gpu.height, 0, rw::Raster::ZBUFFER);
        camera->setNearPlane(0.01f);
        camera->setFarPlane(200.0f);
        world->addCamera(camera);

        ambientLight = rw::Light::create(rw::Light::AMBIENT);
        ambientLight->setColor(0.65f, 0.65f, 0.65f);
        world->addLight(ambientLight);

        dirLight = rw::Light::create(rw::Light::DIRECTIONAL);
        dirLight->setColor(0.65f, 0.65f, 0.65f);
        dirLight->setFrame(rw::Frame::create());
        rw::V3d axis = {1, 0, 0};
        dirLight->getFrame()->rotate(&axis, 145.0f, rw::COMBINEREPLACE);
        world->addLight(dirLight);

        rw::Texture::findCB = textureFind;
        rw::Texture::setCreateDummies(true);

        if (*workPath)
            openWorkspace();
        if (*gamePath) {
            try {
                assets.open(resolveEditorPath(gamePath));
                if (!assets.available[set] && assets.available[set == 0 ? 2 : 0])
                    set = set == 0 ? 2 : 0;
                auto first = std::find_if(assets.vehicles.begin(), assets.vehicles.end(),
                                          [](const Vehicle &v) { return v.supported(); });
                selected = first == assets.vehicles.end() ? 0 : (int)(first - assets.vehicles.begin());
                loadModel();
                checkReviews();
            } catch (const std::exception &e) {
                message = e.what();
                smokeOk = false;
            }
        }
        if (smokeFrames) {
            smokeOk = smokeOk && clump && modelTextures && modelWheels && !fingerprintNow.empty();
            std::printf("Vehicle editor smoke: %s; catalogue=%zu\n", smokeOk ? "PASS" : "FAIL",
                        assets.vehicles.size());
            std::fflush(stdout);
        }

        Desktop::SetToolUi(drawUiOverlay);
        if (ImGui::GetCurrentContext())
            ImGui::GetIO().IniFilename = imguiSettingsPath.c_str();

        auto prevTime = std::chrono::steady_clock::now();
        while (!editorQuit && !Desktop::QuitRequested()) {
            const auto frameStart = std::chrono::steady_clock::now();
            const float dt = std::clamp(
                std::chrono::duration<float>(frameStart - prevTime).count(), 0.001f, 0.1f);
            prevTime = frameStart;

            Desktop::Pump();
            if (Desktop::QuitRequested()) {
                if (dirty)
                    save();
                break;
            }
            Desktop::BeginUi();
            if (ImGui::GetCurrentContext() && ImGui::GetIO().IniFilename != imguiSettingsPath.c_str())
                ImGui::GetIO().IniFilename = imguiSettingsPath.c_str();

            rw::vulkan::setClearColour(
                (rw::uint8)std::clamp((int)(background[0] * 255.f), 0, 255),
                (rw::uint8)std::clamp((int)(background[1] * 255.f), 0, 255),
                (rw::uint8)std::clamp((int)(background[2] * 255.f), 0, 255));
            if (rw::vulkan::beginFrame(gpu.image, gpu.view)) {
                draw(dt);
                rw::vulkan::endFrame();
            }
            Desktop::Present(gpu.image, gpu.view, gpu.width, gpu.height, 0.0f, 1);
            Desktop::EndUi();

            if (fpsLimit > 0 && !smokeFrames && !editorQuit)
                editor::waitForFrame(frameStart, fpsLimit);
        }
    } catch (const std::exception &ex) {
        std::cerr << "Liberty Vehicle Editor error: " << ex.what() << '\n';
        smokeOk = false;
    }

    if (preferencesWritable)
        savePreferences(true);
    Desktop::SetToolUi(nullptr);
    if (gpu.device)
        vkDeviceWaitIdle(gpu.device);
    clearModel();
    shutdownEditorRender();
    for (auto &d : genericDictionaries) {
        if (d) {
            d->destroy();
            d = nullptr;
        }
    }
    if (world) {
        if (dirLight) {
            world->removeLight(dirLight);
            if (auto *f = dirLight->getFrame()) {
                dirLight->setFrame(nullptr);
                f->destroy();
            }
            dirLight->destroy();
        }
        if (ambientLight) {
            world->removeLight(ambientLight);
            ambientLight->destroy();
        }
        if (camera) {
            world->removeCamera(camera);
            if (camera->frameBuffer) {
                camera->frameBuffer->destroy();
                camera->frameBuffer = nullptr;
            }
            if (camera->zBuffer) {
                camera->zBuffer->destroy();
                camera->zBuffer = nullptr;
            }
            if (auto *f = camera->getFrame()) {
                camera->setFrame(nullptr);
                f->destroy();
            }
            camera->destroy();
        }
        world->destroy();
        world = nullptr;
    }
    if (rwStarted) rw::Engine::stop();
    if (rwOpened) rw::Engine::close();
    if (rwInitialized) rw::Engine::term();
    gpu.close();
    if (desktopOpened) Desktop::Close();

    if (smokeFrames && (!smokeOk || smokeFailures))
        return EXIT_FAILURE;
    return 0;
}
