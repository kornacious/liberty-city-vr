#include "EditorState.h"

rw::EngineOpenParams engineOpenParams;
rw::World *world;
rw::Camera *camera;
int nodeOffset;
rw::Clump *clump;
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
auto preferencesChangedAt = std::chrono::steady_clock::now();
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
auto liveChangedAt = std::chrono::steady_clock::now();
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

Preferences capturePreferences() {
    Preferences p;
    p.paths["GameFolder"] = gamePath;
    p.paths["WorkspaceFolder"] = workPath;
    p.paths["Manager"] = managerPath;
    p.paths["ADB"] = adbPath;
    p.paths["PCVRData"] = pcvrData;
    p.paths["PCVRUser"] = pcvrUser;
    p.set("TransferTarget", transferTarget);
    for (auto key : {"GameFolder", "WorkspaceFolder", "PCVRData", "PCVRUser"})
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

sk::EventStatus AppEventHandler(sk::Event event, void *param) {
    using namespace sk;
    if (event == INITIALIZE) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        globals.windowtitle = "Liberty City VR - Vehicle Placement Editor";
        globals.width = 1440;
        globals.height = 1000;
        auto executable = fs::absolute(args.argv[0]);
#ifdef _WIN32
        wchar_t module[32768];
        DWORD length = GetModuleFileNameW(nullptr, module, 32768);
        if (length && length < 32768)
            executable = fs::path(std::wstring(module, length));
#else
        std::error_code executableError;
        auto module = fs::read_symlink("/proc/self/exe", executableError);
        if (!executableError)
            executable = module;
#endif
        auto executableFolder = executable.parent_path();
        preferencesPath = executableFolder / "vehicle-editor.ini";
        imguiSettingsPath = (executableFolder / "vehicle-editor-ui.ini").string();
        ImGui::GetIO().IniFilename = imguiSettingsPath.c_str();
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
            } else
                preferencesWritable = false;
        }
        for (int i = 1; i < args.argc; i++) {
            std::string a = args.argv[i];
            if (a == "--game" && i + 1 < args.argc)
                std::snprintf(gamePath, sizeof(gamePath), "%s", args.argv[++i]);
            else if (a == "--workspace" && i + 1 < args.argc)
                std::snprintf(workPath, sizeof(workPath), "%s", args.argv[++i]);
            else if (a == "--target" && i + 1 < args.argc)
                transferTarget = std::string(args.argv[++i]) == "pcvr" ? 1 : 0;
            else if (a == "--pcvr-data" && i + 1 < args.argc)
                std::snprintf(pcvrData, sizeof(pcvrData), "%s", args.argv[++i]);
            else if (a == "--pcvr-user" && i + 1 < args.argc)
                std::snprintf(pcvrUser, sizeof(pcvrUser), "%s", args.argv[++i]);
            else if (a == "--smoke" && i + 1 < args.argc)
                smokeFrames = std::atoi(args.argv[++i]);
            else if (a == "--smoke-all") {
                smokeAll = true;
                smokeFrames = 1;
            }
        }
        return EVENTPROCESSED;
    }
    if (event == PLUGINATTACH) {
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
        return EVENTPROCESSED;
    }
    if (event == RWINITIALIZE) {
        if (!sk::InitRW())
            return EVENTERROR;
        glfwSetScrollCallback(*engineOpenParams.window, [](GLFWwindow *, double, double y) {
            ImGui::GetIO().MouseWheel += (float)y;
        });
        world = rw::World::create();
        camera = sk::CameraCreate(globals.width, globals.height, 1);
        camera->setNearPlane(.01f);
        camera->setFarPlane(200);
        world->addCamera(camera);
        auto ambient = rw::Light::create(rw::Light::AMBIENT);
        ambient->setColor(.65f, .65f, .65f);
        world->addLight(ambient);
        auto light = rw::Light::create(rw::Light::DIRECTIONAL);
        light->setColor(.65f, .65f, .65f);
        light->setFrame(rw::Frame::create());
        rw::V3d axis = {1, 0, 0};
        light->getFrame()->rotate(&axis, 145, rw::COMBINEREPLACE);
        world->addLight(light);
        rw::Texture::findCB = textureFind;
        rw::Texture::setCreateDummies(true);
        ImGui_ImplRW_Init();
        if (*workPath)
            openWorkspace();
        if (*gamePath) {
            try {
                assets.open(gamePath);
                if (!assets.available[set] && assets.available[set == 0 ? 2 : 0]) set = set == 0 ? 2 : 0;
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
        return EVENTPROCESSED;
    }
    ImGuiEventHandler(event, param);
    if (event == IDLE) {
        auto frameStart = std::chrono::steady_clock::now();
        draw(*(float *)param);
        if (fpsLimit > 0 && !smokeFrames && !globals.quit)
            editor::waitForFrame(frameStart, fpsLimit);
        return EVENTPROCESSED;
    }
    if (event == RESIZE && camera) {
        auto r = (rw::Rect *)param;
        if (r->w < 1)
            r->w = 1;
        if (r->h < 1)
            r->h = 1;
        globals.width = r->w;
        globals.height = r->h;
        sk::CameraSize(camera, r);
        return EVENTPROCESSED;
    }
    if (event == QUIT || (event == KEYDOWN && *(int *)param == KEY_ESC)) {
        closeRequested = true;
        return EVENTPROCESSED;
    }
    if (event == RWTERMINATE) {
        if (preferencesWritable)
            savePreferences(true);
        clearModel();
        for (auto d : genericDictionaries)
            if (d)
                d->destroy();
        ImGui_ImplRW_Shutdown();
        sk::TerminateRW();
        // The shared skeleton returns zero after termination. Validation runs
        // must still signal missing models/textures through their process status.
        if (smokeFrames && (!smokeOk || smokeFailures))
            std::exit(EXIT_FAILURE);
        return EVENTPROCESSED;
    }
    return EVENTNOTPROCESSED;
}
