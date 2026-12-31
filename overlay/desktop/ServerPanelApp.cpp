#include "ServerPanelApp.h"
#include "ServerWireframeMapData.inc"
#include "DesktopMirror.h"
#include "PcvrStartup.h"
#include "QuestUpstatePackage.h"
#include "NetCoordinator.h"
#include "NetDiscovery.h"
#include "NetDistributedWorld.h"
#include "NetManifest.h"
#include "NetMatchRules.h"
#include "NetProtocol.h"
#include "NetRoomBroker.h"
#include "NetStudioConfig.h"
#include "NetTransport.h"
#include "NetWantedEscalation.h"

#include "imgui.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#endif

namespace ServerPanel {
namespace {

using namespace lcvr::net;
using Clock = std::chrono::steady_clock;

std::atomic<bool> gStopSignal{ false };

void OnSignal(int)
{
	gStopSignal.store(true, std::memory_order_relaxed);
}

constexpr ArenaMapId kServerSelectableArenas[] = {
	ArenaMapId::LibertyCity,
	ArenaMapId::Portland,
	ArenaMapId::Staunton,
	ArenaMapId::Shoreside,
	ArenaMapId::Chinatown,
	ArenaMapId::TheDocks,
	ArenaMapId::BellevillePark,
	ArenaMapId::FortStaunton,
	ArenaMapId::Torrington,
	ArenaMapId::TheTower,
	ArenaMapId::IndustrialPark,
	ArenaMapId::FrancisAirport,
	ArenaMapId::CochraneDam
};
constexpr int kServerArenaCount = static_cast<int>(sizeof(kServerSelectableArenas) / sizeof(kServerSelectableArenas[0]));
constexpr const char *kServerArenaLabels[] = {
	"LIBERTY CITY (OPEN WORLD)",
	"PORTLAND (FULL ISLAND)",
	"STAUNTON ISLAND (FULL ISLAND)",
	"SHORESIDE VALE (FULL ISLAND)",
	"CHINATOWN (PORTLAND ARENA)",
	"PORTLAND DOCKS (PORTLAND ARENA)",
	"BELLEVILLE PARK (STAUNTON ARENA)",
	"FORT STAUNTON / CAMPUS (STAUNTON ARENA)",
	"TORRINGTON / CASINO (STAUNTON ARENA)",
	"BEDFORD POINT / TOWER (STAUNTON ARENA)",
	"PIKE CREEK / INDUSTRIAL (SHORESIDE ARENA)",
	"FRANCIS AIRPORT (SHORESIDE ARENA)",
	"COCHRANE DAM / CEDAR GROVE (SHORESIDE ARENA)"
};

// Clean 11-mode roster: FreeRoamNoTraffic retired (use Traffic: Off inside Co-op Sandbox);
// Stealth DM / TDM folded into the Stealth Ruleset checkbox under DM / TDM.
constexpr GameModeId kServerSelectableModes[] = {
	GameModeId::FreeRoamCoop,
	GameModeId::WaveSurvival,
	GameModeId::FenTy0_Deathmatch,
	GameModeId::FenTy2_TeamDeathmatch,
	GameModeId::FenTy4_StashTheCash,
	GameModeId::FenTy5_CaptureTheFlag,
	GameModeId::FenTy6_RatRace,
	GameModeId::FenTy7_Domination,
	GameModeId::GtaRace,
	GameModeId::CopsAndCrooks,
	GameModeId::StoryCoop
};
constexpr int kServerModeCount = static_cast<int>(sizeof(kServerSelectableModes) / sizeof(kServerSelectableModes[0]));

// Minimal self-contained Vulkan context + 16x16 dark-slate backdrop image so
// Desktop::Present renders the ImGui control panel with zero re3 / librw linkage.
struct MinimalPanelVulkan {
	VkInstance instance = VK_NULL_HANDLE;
	VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	VkQueue queue = VK_NULL_HANDLE;
	uint32_t queueFamily = 0;
	VkCommandPool cmdPool = VK_NULL_HANDLE;
	VkImage backdropImage = VK_NULL_HANDLE;
	VkDeviceMemory backdropMemory = VK_NULL_HANDLE;
	VkImageView backdropView = VK_NULL_HANDLE;

	static void Check(VkResult r, const char *what)
	{
		if(r != VK_SUCCESS)
			throw std::runtime_error(std::string(what) + " (Vulkan " + std::to_string(r) + ")");
	}

	void Open()
	{
		VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
		app.pApplicationName = "Liberty City VR Dedicated Server";
		app.apiVersion = VK_API_VERSION_1_1;

		unsigned extCount = 0;
		const char *const *exts = Desktop::VulkanExtensions(extCount);
		VkInstanceCreateInfo ici{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
		ici.pApplicationInfo = &app;
		ici.enabledExtensionCount = extCount;
		ici.ppEnabledExtensionNames = exts;
		Check(vkCreateInstance(&ici, nullptr, &instance), "vkCreateInstance");

		VkSurfaceKHR surface = VK_NULL_HANDLE;
		if(!SDL_Vulkan_CreateSurface(static_cast<SDL_Window *>(Desktop::WindowHandle()), instance, nullptr, &surface))
			throw std::runtime_error("SDL_Vulkan_CreateSurface failed");

		try {
			uint32_t devCount = 0;
			Check(vkEnumeratePhysicalDevices(instance, &devCount, nullptr), "vkEnumeratePhysicalDevices");
			std::vector<VkPhysicalDevice> devs(devCount);
			Check(vkEnumeratePhysicalDevices(instance, &devCount, devs.data()), "vkEnumeratePhysicalDevices");

			int bestScore = -1;
			for(VkPhysicalDevice pd : devs){
				VkPhysicalDeviceProperties props{};
				vkGetPhysicalDeviceProperties(pd, &props);
				if(props.apiVersion < VK_API_VERSION_1_1) continue;
				uint32_t qCount = 0;
				vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
				std::vector<VkQueueFamilyProperties> qProps(qCount);
				vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, qProps.data());
				for(uint32_t qi = 0; qi < qCount; ++qi){
					VkBool32 present = VK_FALSE;
					vkGetPhysicalDeviceSurfaceSupportKHR(pd, qi, surface, &present);
					if(present && (qProps[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT)){
						const int score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 2 : 1;
						if(score > bestScore){
							bestScore = score;
							physicalDevice = pd;
							queueFamily = qi;
						}
					}
				}
			}
			if(physicalDevice == VK_NULL_HANDLE)
				throw std::runtime_error("No Vulkan 1.1 graphics/present GPU found");

			const float prio = 1.0f;
			VkDeviceQueueCreateInfo qci{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
			qci.queueFamilyIndex = queueFamily;
			qci.queueCount = 1;
			qci.pQueuePriorities = &prio;

			const char *swapchainExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
			VkDeviceCreateInfo dci{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
			dci.queueCreateInfoCount = 1;
			dci.pQueueCreateInfos = &qci;
			dci.enabledExtensionCount = 1;
			dci.ppEnabledExtensionNames = &swapchainExt;
			Check(vkCreateDevice(physicalDevice, &dci, nullptr, &device), "vkCreateDevice");
			vkGetDeviceQueue(device, queueFamily, 0, &queue);

			// Create 16x16 2-layer backdrop image initialized to dark slate in COLOR_ATTACHMENT_OPTIMAL.
			VkImageCreateInfo imgCi{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
			imgCi.imageType = VK_IMAGE_TYPE_2D;
			imgCi.format = VK_FORMAT_R8G8B8A8_UNORM;
			imgCi.extent = { 16, 16, 1 };
			imgCi.mipLevels = 1;
			imgCi.arrayLayers = 2;
			imgCi.samples = VK_SAMPLE_COUNT_1_BIT;
			imgCi.tiling = VK_IMAGE_TILING_OPTIMAL;
			imgCi.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
			Check(vkCreateImage(device, &imgCi, nullptr, &backdropImage), "vkCreateImage");

			VkMemoryRequirements req{};
			vkGetImageMemoryRequirements(device, backdropImage, &req);
			VkPhysicalDeviceMemoryProperties mp{};
			vkGetPhysicalDeviceMemoryProperties(physicalDevice, &mp);
			uint32_t memIdx = UINT32_MAX;
			for(uint32_t i = 0; i < mp.memoryTypeCount; ++i){
				if((req.memoryTypeBits & (1u << i)) &&
				   (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){
					memIdx = i;
					break;
				}
			}
			if(memIdx == UINT32_MAX)
				throw std::runtime_error("No device-local memory for backdrop image");
			VkMemoryAllocateInfo mai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
			mai.allocationSize = req.size;
			mai.memoryTypeIndex = memIdx;
			Check(vkAllocateMemory(device, &mai, nullptr, &backdropMemory), "vkAllocateMemory");
			Check(vkBindImageMemory(device, backdropImage, backdropMemory, 0), "vkBindImageMemory");

			VkImageViewCreateInfo ivci{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			ivci.image = backdropImage;
			ivci.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
			ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
			ivci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 };
			Check(vkCreateImageView(device, &ivci, nullptr, &backdropView), "vkCreateImageView");

			VkCommandPoolCreateInfo cpci{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
			cpci.queueFamilyIndex = queueFamily;
			cpci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
			Check(vkCreateCommandPool(device, &cpci, nullptr, &cmdPool), "vkCreateCommandPool");

			VkCommandBuffer cmd = VK_NULL_HANDLE;
			VkCommandBufferAllocateInfo cbai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
			cbai.commandPool = cmdPool;
			cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			cbai.commandBufferCount = 1;
			Check(vkAllocateCommandBuffers(device, &cbai, &cmd), "vkAllocateCommandBuffers");

			VkCommandBufferBeginInfo cbbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
			cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			Check(vkBeginCommandBuffer(cmd, &cbbi), "vkBeginCommandBuffer");

			VkImageMemoryBarrier toDst{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			toDst.image = backdropImage;
			toDst.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 };
			toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nullptr, 0, nullptr, 1, &toDst);

			VkClearColorValue clearCol{};
			clearCol.float32[0] = 0.06f;
			clearCol.float32[1] = 0.08f;
			clearCol.float32[2] = 0.12f;
			clearCol.float32[3] = 1.0f;
			VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 };
			vkCmdClearColorImage(cmd, backdropImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearCol, 1, &range);

			VkImageMemoryBarrier toColor{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			toColor.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			toColor.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			toColor.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			toColor.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			toColor.image = backdropImage;
			toColor.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 };
			toColor.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			toColor.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				0, 0, nullptr, 0, nullptr, 1, &toColor);

			Check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
			VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
			si.commandBufferCount = 1;
			si.pCommandBuffers = &cmd;
			Check(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit");
			Check(vkQueueWaitIdle(queue), "vkQueueWaitIdle");
			vkFreeCommandBuffers(device, cmdPool, 1, &cmd);
		}catch(...){
			vkDestroySurfaceKHR(instance, surface, nullptr);
			throw;
		}
		vkDestroySurfaceKHR(instance, surface, nullptr);

		if(!Desktop::InitializeGpu(instance, physicalDevice, device, queue, queueFamily))
			throw std::runtime_error("Desktop::InitializeGpu failed");
	}

	void Close()
	{
		if(device != VK_NULL_HANDLE){
			vkDeviceWaitIdle(device);
			Desktop::ShutdownGpu();
			if(cmdPool != VK_NULL_HANDLE) vkDestroyCommandPool(device, cmdPool, nullptr);
			if(backdropView != VK_NULL_HANDLE) vkDestroyImageView(device, backdropView, nullptr);
			if(backdropImage != VK_NULL_HANDLE) vkDestroyImage(device, backdropImage, nullptr);
			if(backdropMemory != VK_NULL_HANDLE) vkFreeMemory(device, backdropMemory, nullptr);
			vkDestroyDevice(device, nullptr);
		}
		if(instance != VK_NULL_HANDLE)
			vkDestroyInstance(instance, nullptr);
		instance = VK_NULL_HANDLE;
		physicalDevice = VK_NULL_HANDLE;
		device = VK_NULL_HANDLE;
		queue = VK_NULL_HANDLE;
		cmdPool = VK_NULL_HANDLE;
		backdropImage = VK_NULL_HANDLE;
		backdropMemory = VK_NULL_HANDLE;
		backdropView = VK_NULL_HANDLE;
	}
};

std::filesystem::path ExecutableDir()
{
#if defined(_WIN32)
	wchar_t buf[MAX_PATH]{};
	const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
	if(len > 0)
		return std::filesystem::path(buf).parent_path();
	return std::filesystem::current_path();
#else
	char buf[4096]{};
	const ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
	if(len > 0){
		buf[len] = '\0';
		return std::filesystem::path(buf).parent_path();
	}
	return std::filesystem::current_path();
#endif
}

struct LaunchedFlatClient {
	std::string name;
#if defined(_WIN32)
	HANDLE processHandle = nullptr;
	DWORD pid = 0;
#else
	pid_t pid = -1;
#endif
};

bool SpawnFlatscreenClientProcess(uint16_t port, const std::string &playerName,
                                  LaunchedFlatClient &outProc, std::string &outStatus)
{
	outProc = {};
	outProc.name = playerName;
	const std::filesystem::path dir = ExecutableDir();
#if defined(_WIN32)
	const std::filesystem::path exe = dir / "libertyvr-flat-client.exe";
	if(!std::filesystem::exists(exe)){
		outStatus = "libertyvr-flat-client.exe not found next to server binary.";
		return false;
	}
	std::string cmd = "\"" + exe.string() + "\" --connect 127.0.0.1 --port " +
		std::to_string(port) + " --name \"" + playerName + "\"";
	STARTUPINFOA si{};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi{};
	std::vector<char> mutableCmd(cmd.begin(), cmd.end());
	mutableCmd.push_back('\0');
	if(!CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
	                   CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)){
		outStatus = "Failed to spawn libertyvr-flat-client.exe.";
		return false;
	}
	CloseHandle(pi.hThread);
	outProc.processHandle = pi.hProcess;
	outProc.pid = pi.dwProcessId;
	outStatus = "Launched flatscreen client \"" + playerName + "\" -> 127.0.0.1:" + std::to_string(port);
	return true;
#else
	const std::filesystem::path exe = dir / "libertyvr-flat-client";
	if(!std::filesystem::exists(exe)){
		outStatus = "libertyvr-flat-client not found in " + dir.string();
		return false;
	}
	const std::string portStr = std::to_string(port);
	const pid_t pid = ::fork();
	if(pid < 0){
		outStatus = "fork() failed while spawning libertyvr-flat-client.";
		return false;
	}
	if(pid == 0){
		::setsid();
		const std::string exeStr = exe.string();
		char *argv[] = {
			const_cast<char *>(exeStr.c_str()),
			const_cast<char *>("--connect"),
			const_cast<char *>("127.0.0.1"),
			const_cast<char *>("--port"),
			const_cast<char *>(portStr.c_str()),
			const_cast<char *>("--name"),
			const_cast<char *>(playerName.c_str()),
			nullptr
		};
		::execv(exeStr.c_str(), argv);
		::_exit(127);
	}
	outProc.pid = pid;
	outStatus = "Launched flatscreen client \"" + playerName + "\" (PID " + std::to_string(pid) +
		") -> 127.0.0.1:" + portStr;
	return true;
#endif
}

void PruneExitedFlatClients(std::vector<LaunchedFlatClient> &clients)
{
	auto it = clients.begin();
	while(it != clients.end()){
#if defined(_WIN32)
		if(it->processHandle == nullptr){
			it = clients.erase(it);
			continue;
		}
		if(WaitForSingleObject(it->processHandle, 0) == WAIT_OBJECT_0){
			CloseHandle(it->processHandle);
			it->processHandle = nullptr;
			it = clients.erase(it);
			continue;
		}
#else
		if(it->pid <= 0){
			it = clients.erase(it);
			continue;
		}
		int status = 0;
		const pid_t res = ::waitpid(it->pid, &status, WNOHANG);
		if(res == it->pid || res < 0){
			it = clients.erase(it);
			continue;
		}
#endif
		++it;
	}
}

size_t TerminateLaunchedFlatClients(std::vector<LaunchedFlatClient> &clients)
{
	PruneExitedFlatClients(clients);
	if(clients.empty())
		return 0;

	const size_t count = clients.size();
#if defined(_WIN32)
	for(auto &c : clients){
		if(c.processHandle != nullptr){
			TerminateProcess(c.processHandle, 0);
		}
	}
	for(auto &c : clients){
		if(c.processHandle != nullptr){
			WaitForSingleObject(c.processHandle, 1500);
			CloseHandle(c.processHandle);
			c.processHandle = nullptr;
		}
	}
	clients.clear();
#else
	// Send SIGTERM to each child's process group (-pid) so libertyvr-flat-client exits cleanly.
	for(const auto &c : clients){
		if(c.pid > 0)
			::kill(-c.pid, SIGTERM);
	}
	const auto deadline = Clock::now() + std::chrono::milliseconds(1200);
	while(!clients.empty() && Clock::now() < deadline){
		PruneExitedFlatClients(clients);
		if(!clients.empty())
			std::this_thread::sleep_for(std::chrono::milliseconds(25));
	}
	for(const auto &c : clients){
		if(c.pid > 0){
			::kill(-c.pid, SIGKILL);
			int status = 0;
			::waitpid(c.pid, &status, 0);
		}
	}
	clients.clear();
#endif
	return count;
}

int RunSelfTest()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 20, 4, 0, 0x7777u });

	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::LibertyCity;
	cfg.manifest.traffic = TrafficDensityMode::Normal;
	cfg.manifest.wanted = WantedPolicy::PerPlayer;
	cfg.manifest.maxPlayers = 16;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x1001u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	if(!server.Start()){
		std::fprintf(stderr, "self-test FAIL: coordinator start\n");
		return 1;
	}

	SessionManifest m0 = cfg.manifest;
	m0.hostTier = HostTier::StandaloneHeadset;
	NetClientSession c0(m0, "QuestHost", std::make_unique<LoopbackSimTransport>(hub), 0x2001u);

	SessionManifest m1 = cfg.manifest;
	m1.hostTier = HostTier::DesktopPcvr;
	NetClientSession c1(m1, "FlatTester1", std::make_unique<LoopbackSimTransport>(hub), 0x3001u);

	if(!c0.Connect("127.0.0.1", server.BoundPort()) || !c1.Connect("127.0.0.1", server.BoundPort())){
		std::fprintf(stderr, "self-test FAIL: connect\n");
		return 1;
	}

	uint32_t nowMs = 0;
	auto pump = [&](int ticks) {
		for(int t = 0; t < ticks; ++t){
			nowMs += 33;
			server.Step(nowMs);
			c0.Step(nowMs);
			c1.Step(nowMs);
		}
	};
	pump(20);
	if(c0.GetState() != NetClientSession::State::Connected || c1.GetState() != NetClientSession::State::Connected){
		std::fprintf(stderr, "self-test FAIL: handshake\n");
		return 1;
	}

	// Send initial positions near Portland street so adoption range checks have valid peer positions.
	NetVrRigSnapshot r0{}, r1{};
	r0.rootPos = { 900.0f, -430.0f, 15.0f };
	r1.rootPos = { 925.0f, -430.0f, 15.0f };
	r0.SetWantedAndFlags(0, false, true);
	r1.SetWantedAndFlags(3, false, false);
	c0.SendVrRigSnapshot(r0);
	c1.SendVrRigSnapshot(r1);
	pump(10);

	// 1. V3 tempId -> netId ambient car claim.
	c0.ClaimLocalAmbientEntity(42u, NetEntityKind::Vehicle, 116u, { 910.0f, -430.0f, 15.0f }, 0u, 1u, 2u, 0, -1);
	pump(10);
	EntityAssignNetIdEvent assign{};
	if(!c0.PopAssignedEntityNetId(assign) || assign.tempId != 42u || assign.entityId == kInvalidEntityId){
		std::fprintf(stderr, "self-test FAIL: EntityTempClaim -> EntityAssignNetId\n");
		return 1;
	}

	// 2. Client 1 claims seat 0 -> in-place CarPromoted under same netId.
	c1.RequestVehicleSeat(assign.entityId, 0u);
	pump(10);
	CarPromotedEvent promo{};
	if(!c1.PopCarPromotedEvent(promo) || promo.vehicleId != assign.entityId || promo.driverPlayerId != c1.LocalPlayerId()){
		std::fprintf(stderr, "self-test FAIL: ambient CarPromoted\n");
		return 1;
	}

	// 3. Client 1 leaves seat 0 -> custodian assigned -> VehicleSettled clears custody.
	c1.RequestLeaveVehicleSeat(assign.entityId);
	pump(10);
	VehicleCustodyEvent cust{};
	if(!c1.PopVehicleCustodyEvent(cust) || cust.custodianPlayerId != c1.LocalPlayerId()){
		std::fprintf(stderr, "self-test FAIL: VehicleCustody on exit\n");
		return 1;
	}
	c1.SendVehicleSettled(assign.entityId);
	pump(10);
	if(!c1.PopVehicleCustodyEvent(cust) || cust.custodianPlayerId != kInvalidPlayerId){
		std::fprintf(stderr, "self-test FAIL: VehicleSettled clear\n");
		return 1;
	}

	// 4. Voluntary release adopts to nearby peer instead of despawning.
	c1.ReleaseAmbientEntity(assign.entityId);
	pump(10);
	EntityAdoptEvent adopt{};
	if(!c0.PopEntityAdoptEvent(adopt) || adopt.entityId != assign.entityId || adopt.newOwnerPlayerId != c0.LocalPlayerId()){
		std::fprintf(stderr, "self-test FAIL: EntityAdopt handoff\n");
		return 1;
	}

	auto validateWireframe = [](const ServerWireframeMap::MapDataset &ds, bool expected) -> bool {
		if(!expected) return ds.pointCount == 0u && ds.coastlineCount == 0u && ds.roadCount == 0u;
		if(!ds.points || ds.pointCount == 0u || !ds.coastlines || ds.coastlineCount == 0u) return false;
		auto checkPolys = [&](const ServerWireframeMap::MapPolyline *polys, uint32_t count) -> bool {
			for(uint32_t i = 0; i < count; ++i){
				if(polys[i].count < 2u || polys[i].offset + polys[i].count > ds.pointCount) return false;
			}
			return true;
		};
		if(!checkPolys(ds.coastlines, ds.coastlineCount)) return false;
		if(ds.roadCount > 0u && (!ds.roads || !checkPolys(ds.roads, ds.roadCount))) return false;
		for(uint32_t i = 0; i < ds.pointCount; ++i){
			if(ds.points[i].x < -2000 || ds.points[i].x > 2000 || ds.points[i].y < -2000 || ds.points[i].y > 2000)
				return false;
		}
		return true;
	};
	if(!validateWireframe(ServerWireframeMap::kStockWireframe, ServerWireframeMap::kHasStockWireframe) ||
	   !validateWireframe(ServerWireframeMap::kUpstateWireframe, ServerWireframeMap::kHasUpstateWireframe)){
		std::fprintf(stderr, "self-test FAIL: embedded wireframe map dataset integrity check\n");
		return 1;
	}

	std::printf("libertyvr-server V3 self-test PASS (room=%s, proto=v%u, rigBytes=%zu, wireframe=stock:%s,upstate:%s)\n",
		server.RoomCode().c_str(), unsigned(kProtocolVersion), kVrRigSnapshotWireBytes,
		ServerWireframeMap::kHasStockWireframe ? "yes" : "no",
		ServerWireframeMap::kHasUpstateWireframe ? "yes" : "no");
	return 0;
}

struct ServerUiState {
	char serverNameBuf[64]{};
	int port = kDefaultGamePort;
	int maxPlayers = 16;
	int modeIdx = 0;    // FreeRoamCoop
	int arenaIdx = 0;   // LibertyCity
	int engineVariantIdx = 0;  // 0=Classic, 1=Upstate
	int weaponVariantIdx = 0;  // 0=StockGta3, 1=TriPack3
	int coopDifficultyIdx = 1; // CoopBalanced
	int coopSharedLives = 2;   // 0..10
	int trafficIdx = 2; // Normal
	int wantedIdx = 1;  // PerPlayer
	int maxWantedStars = 6;
	int matchKillLimit = 20;
	int matchTimeLimitMin = 5;
	int matchTargetRounds = 6;
	int objectiveTargetValue = 0; // 0 = mode smart default
	int raceVehicleClassIdx = 0;  // 0=Sports(Banshee)..5=Chaos(Rhino)
	int minPlayersToStart = 1;
	bool requireStrictEvenTeams = false;
	bool stealthRuleset = false;
	bool friendlyFire = false;
	bool highStarEvasionDecay = false;
	bool allowCheats = false;
	bool unlockAllIslands = true;
	int voiceIdx = 0;
	char brokerIpBuf[64]{};
	int brokerPort = kDefaultBrokerPort;
	bool runLocalBroker = false;
	char lobbyPasswordBuf[36]{};
	bool inviteOnly = false;
	int idleTimeoutSec = 0;
	int maxPacketsPerSec = 240;
	char adminLogFileBuf[128]{};
	char banIpInputBuf[64]{};

	float timeOfDayHour = 12.0f;
	bool advanceClock = true;
	int weather = 0;

	char launchClientNameBuf[32]{};
	int launchedClientCounter = 1;
	bool autoCloseLaunchedFlatClients = true;
	std::vector<LaunchedFlatClient> launchedFlatClients;
	std::string configPath;
	std::string statusBanner = "Server stopped (zero game data required)";
	bool showWireframeRoads = true;
	std::vector<ImVec2> mapPolyScratch;

	bool serverRunning = false;
	std::unique_ptr<NetCoordinator> server;
	LanDiscoveryResponder lanResponder;
	NetRoomBrokerClient brokerClient;
	std::unique_ptr<NetRoomBroker> localBroker;
	std::array<uint8_t, 16> brokerToken{};
	uint32_t lastBrokerRegMs = 0;
	uint32_t lastEnvSyncMs = 0;
	Clock::time_point startTime = Clock::now();
	double lastFrameMs = 0.0;

	~ServerUiState()
	{
#if defined(_WIN32)
		for(auto &c : launchedFlatClients){
			if(c.processHandle != nullptr){
				CloseHandle(c.processHandle);
				c.processHandle = nullptr;
			}
		}
#endif
	}

	uint32_t ClockMs() const
	{
		return static_cast<uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - startTime).count());
	}

	NetStudioSavedConfig CaptureConfig() const
	{
		NetStudioSavedConfig cfg{};
		cfg.serverName = serverNameBuf;
		cfg.port = static_cast<uint16_t>(std::clamp(port, 0, 65535));
		cfg.maxPlayers = static_cast<uint8_t>(std::clamp(maxPlayers, 2, 32));
		cfg.modeIdx = std::clamp(modeIdx, 0, kServerModeCount - 1);
		cfg.arenaIdx = std::clamp(arenaIdx, 0, kServerArenaCount - 1);
		cfg.engineVariantIdx = std::clamp(engineVariantIdx, 0, 1);
		cfg.weaponVariantIdx = std::clamp(weaponVariantIdx, 0, 1);
		cfg.coopDifficultyIdx = std::clamp(coopDifficultyIdx, 0, 3);
		cfg.coopSharedLives = std::clamp(coopSharedLives, 0, 10);
		cfg.trafficIdx = std::clamp(trafficIdx, 0, 2);
		cfg.wantedIdx = std::clamp(wantedIdx, 0, 2);
		cfg.maxWantedStars = std::clamp(maxWantedStars, 1, 6);
		cfg.matchKillLimit = std::clamp(matchKillLimit, 5, 100);
		cfg.matchTimeLimitMin = std::clamp(matchTimeLimitMin, 1, 30);
		cfg.matchTargetRounds = std::clamp(matchTargetRounds, 1, 20);
		cfg.objectiveTargetValue = std::clamp(objectiveTargetValue, 0, 20000);
		cfg.raceVehicleClassIdx = std::clamp(raceVehicleClassIdx, 0, int(kRaceVehicleClassCount) - 1);
		cfg.minPlayersToStart = std::clamp(minPlayersToStart, 1, 16);
		cfg.requireStrictEvenTeams = requireStrictEvenTeams;
		cfg.stealthRuleset = stealthRuleset;
		cfg.friendlyFire = friendlyFire;
		cfg.highStarEvasionDecay = highStarEvasionDecay;
		cfg.allowCheats = allowCheats;
		cfg.unlockAllIslands = unlockAllIslands;
		cfg.voiceIdx = std::clamp(voiceIdx, 0, 2);
		cfg.brokerIp = brokerIpBuf;
		cfg.brokerPort = static_cast<uint16_t>(std::clamp(brokerPort, 1, 65535));
		cfg.lobbyPassword = lobbyPasswordBuf;
		cfg.inviteOnly = inviteOnly;
		cfg.idleTimeoutSec = static_cast<uint32_t>(std::clamp(idleTimeoutSec, 0, 7200));
		cfg.maxPacketsPerSec = static_cast<uint16_t>(std::clamp(maxPacketsPerSec, 60, 2000));
		cfg.adminLogFile = adminLogFileBuf;
		cfg.timeOfDayHour = timeOfDayHour;
		cfg.advanceClock = advanceClock;
		cfg.weather = std::clamp(weather, 0, 3);
		cfg.autoCloseLaunchedFlatClients = autoCloseLaunchedFlatClients;
		return cfg;
	}

	void ApplyConfig(const NetStudioSavedConfig &cfg)
	{
		std::snprintf(serverNameBuf, sizeof(serverNameBuf), "%s", cfg.serverName.c_str());
		port = cfg.port;
		maxPlayers = std::clamp<int>(cfg.maxPlayers, 2, 32);
		modeIdx = std::clamp(cfg.modeIdx, 0, kServerModeCount - 1);
		arenaIdx = std::clamp(cfg.arenaIdx, 0, kServerArenaCount - 1);
		engineVariantIdx = std::clamp(cfg.engineVariantIdx, 0, 1);
		weaponVariantIdx = std::clamp(cfg.weaponVariantIdx, 0, 1);
		coopDifficultyIdx = std::clamp(cfg.coopDifficultyIdx, 0, 3);
		coopSharedLives = std::clamp(cfg.coopSharedLives, 0, 10);
		trafficIdx = std::clamp(cfg.trafficIdx, 0, 2);
		wantedIdx = std::clamp(cfg.wantedIdx, 0, 2);
		maxWantedStars = std::clamp(cfg.maxWantedStars, 1, 6);
		matchKillLimit = std::clamp(cfg.matchKillLimit, 5, 100);
		matchTimeLimitMin = std::clamp(cfg.matchTimeLimitMin, 1, 30);
		matchTargetRounds = std::clamp(cfg.matchTargetRounds, 1, 20);
		objectiveTargetValue = std::clamp(cfg.objectiveTargetValue, 0, 20000);
		raceVehicleClassIdx = std::clamp(cfg.raceVehicleClassIdx, 0, int(kRaceVehicleClassCount) - 1);
		minPlayersToStart = std::clamp(cfg.minPlayersToStart, 1, 16);
		requireStrictEvenTeams = cfg.requireStrictEvenTeams;
		stealthRuleset = cfg.stealthRuleset;
		friendlyFire = cfg.friendlyFire;
		highStarEvasionDecay = cfg.highStarEvasionDecay;
		allowCheats = cfg.allowCheats;
		unlockAllIslands = cfg.unlockAllIslands;
		voiceIdx = std::clamp(cfg.voiceIdx, 0, 2);
		std::snprintf(brokerIpBuf, sizeof(brokerIpBuf), "%s", cfg.brokerIp.c_str());
		brokerPort = std::clamp<int>(cfg.brokerPort, 1, 65535);
		std::snprintf(lobbyPasswordBuf, sizeof(lobbyPasswordBuf), "%s", cfg.lobbyPassword.c_str());
		inviteOnly = cfg.inviteOnly;
		idleTimeoutSec = static_cast<int>(std::clamp<uint32_t>(cfg.idleTimeoutSec, 0u, 7200u));
		maxPacketsPerSec = static_cast<int>(std::clamp<uint16_t>(cfg.maxPacketsPerSec, 60u, 2000u));
		std::snprintf(adminLogFileBuf, sizeof(adminLogFileBuf), "%s", cfg.adminLogFile.c_str());
		timeOfDayHour = std::clamp(cfg.timeOfDayHour, 0.0f, 23.95f);
		advanceClock = cfg.advanceClock;
		weather = std::clamp(cfg.weather, 0, 3);
		autoCloseLaunchedFlatClients = cfg.autoCloseLaunchedFlatClients;
	}

	GameModeId ResolvedSelectedMode() const
	{
		const GameModeId base = kServerSelectableModes[std::clamp(modeIdx, 0, kServerModeCount - 1)];
		if(stealthRuleset){
			if(base == GameModeId::FenTy0_Deathmatch) return GameModeId::FenTy1_DeathmatchStealth;
			if(base == GameModeId::FenTy2_TeamDeathmatch) return GameModeId::FenTy3_TeamDeathmatchStealth;
		}
		return base;
	}

	void ApplySmartDefaultsForServerMode(GameModeId mode)
	{
		minPlayersToStart = static_cast<int>(DefaultMinPlayersForMode(mode));
		objectiveTargetValue = static_cast<int>(DefaultObjectiveTargetForMode(mode));
		if(mode == GameModeId::FreeRoamCoop || mode == GameModeId::StoryCoop){
			arenaIdx = 0; // Liberty City
			trafficIdx = 2; // Normal
			wantedIdx = 1; // PerPlayer
			if(mode == GameModeId::StoryCoop){
				maxPlayers = std::min(maxPlayers, int(kStoryCoopMaxPlayers));
				unlockAllIslands = false;
			}
		}else if(mode == GameModeId::WaveSurvival){
			if(arenaIdx == 0) arenaIdx = 4; // Chinatown
			trafficIdx = 0;
			wantedIdx = 0;
		}else if(mode == GameModeId::GtaRace){
			if(arenaIdx == 0 || arenaIdx >= 4) arenaIdx = 1; // Portland full island
			trafficIdx = 1; // Low
			wantedIdx = 0;
		}else if(mode == GameModeId::CopsAndCrooks){
			if(arenaIdx == 0 || arenaIdx >= 4) arenaIdx = 1; // Portland full island
			trafficIdx = 2; // Normal
			wantedIdx = 0;
		}else{
			if(arenaIdx < 4) arenaIdx = 4; // Chinatown compact arena
			trafficIdx = 0;
			wantedIdx = 0;
		}
	}

	bool StartServer()
	{
		StopServer(false);

		if(runLocalBroker){
			localBroker = std::make_unique<NetRoomBroker>();
			if(!localBroker->Start(static_cast<uint16_t>(std::clamp(brokerPort, 1, 65535)))){
				localBroker.reset();
			}
		}

		const GameModeId effMode = ResolvedSelectedMode();
		if(IsStealthRadarMode(effMode)){
			timeOfDayHour = 23.0f;
			weather = 3; // Foggy night ambush atmosphere
		}

		CoordinatorConfig cfg{};
		cfg.serverName = serverNameBuf[0] ? serverNameBuf : "LCVR Dedicated Server";
		cfg.port = static_cast<uint16_t>(std::clamp(port, 0, 65535));
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.hostTier = HostTier::DedicatedServer;
		cfg.manifest.engine = (engineVariantIdx == 1) ? EngineVariant::Upstate : EngineVariant::Classic;
		cfg.manifest.weapons = (weaponVariantIdx == 1) ? WeaponTableVariant::TriPack3 : WeaponTableVariant::StockGta3;
		const int maxCap = (effMode == GameModeId::StoryCoop) ? int(kStoryCoopMaxPlayers) : 32;
		cfg.manifest.maxPlayers = static_cast<uint8_t>(std::clamp(maxPlayers, 2, maxCap));
		cfg.manifest.mode = effMode;
		cfg.manifest.coopDifficulty = static_cast<CoopDifficultyPreset>(std::clamp(coopDifficultyIdx, 0, 3));
		cfg.manifest.coopSharedLives = static_cast<uint8_t>(std::clamp(coopSharedLives, 0, 10));
		cfg.manifest.arena = (effMode == GameModeId::StoryCoop)
			? ArenaMapId::LibertyCity
			: kServerSelectableArenas[std::clamp(arenaIdx, 0, kServerArenaCount - 1)];
		cfg.manifest.traffic = static_cast<TrafficDensityMode>(std::clamp(trafficIdx, 0, 2));
		cfg.manifest.wanted = (effMode == GameModeId::WaveSurvival)
			? WantedPolicy::Disabled
			: static_cast<WantedPolicy>(std::clamp(wantedIdx, 0, 2));
		cfg.manifest.maxWantedStars = static_cast<uint8_t>(std::clamp(maxWantedStars, 1, 6));
		cfg.manifest.highStarEvasionDecay = highStarEvasionDecay;
		cfg.manifest.allowCheats = allowCheats;
		cfg.manifest.unlockAllIslands = unlockAllIslands;
		cfg.manifest.friendlyFire = friendlyFire;
		cfg.manifest.requireStrictEvenTeams = requireStrictEvenTeams;
		cfg.manifest.minPlayersToStart = static_cast<uint8_t>(std::clamp(minPlayersToStart, 1, 16));
		cfg.manifest.matchTargetRounds = static_cast<uint8_t>(std::clamp(matchTargetRounds, 1, 20));
		cfg.manifest.matchKillLimit = static_cast<uint16_t>(std::clamp(matchKillLimit, 5, 100));
		cfg.manifest.matchTimeLimitSec = static_cast<uint16_t>(std::clamp(matchTimeLimitMin, 1, 30) * 60);
		cfg.manifest.objectiveTargetValue = static_cast<uint16_t>(std::clamp(objectiveTargetValue, 0, 20000));
		cfg.manifest.raceVehicleClass = static_cast<RaceVehicleClass>(std::clamp(raceVehicleClassIdx, 0, int(kRaceVehicleClassCount) - 1));
		cfg.matchKillLimit = cfg.manifest.matchKillLimit;
		cfg.matchTimeLimitSec = cfg.manifest.matchTimeLimitSec;
		cfg.lobbyPassword = lobbyPasswordBuf;
		cfg.inviteOnly = inviteOnly;
		cfg.idleTimeoutSec = static_cast<uint32_t>(std::clamp(idleTimeoutSec, 0, 7200));
		cfg.maxPacketsPerSec = static_cast<uint16_t>(std::clamp(maxPacketsPerSec, 60, 2000));
		cfg.adminLogFile = adminLogFileBuf;
		cfg.identityKeyFile = "lcvr_server_identity.key";

		std::unique_ptr<INetTransport> srvTransport = CreateEnetUdpTransport();
		if(brokerIpBuf[0] != '\0'){
			FillSecureRandom(brokerToken.data(), brokerToken.size(), 0);
			LanDiscoveryBeacon preBeacon{};
			preBeacon.gamePort = cfg.port ? cfg.port : kDefaultGamePort;
			preBeacon.maxPlayers = cfg.manifest.maxPlayers;
			preBeacon.hostTier = cfg.manifest.hostTier;
			preBeacon.mode = cfg.manifest.mode;
			preBeacon.arena = cfg.manifest.arena;
			preBeacon.serverName = cfg.serverName;
			preBeacon.engine = cfg.manifest.engine;
			preBeacon.weapons = cfg.manifest.weapons;
			srvTransport = CreateHybridEnetRelayTransport(
				std::move(srvTransport), brokerIpBuf,
				static_cast<uint16_t>(std::clamp(brokerPort, 1, 65535)),
				"", preBeacon, brokerToken);
		}
		server = std::make_unique<NetCoordinator>(cfg, std::move(srvTransport));
		if(!server->Start()){
			server.reset();
			statusBanner = "ERROR: Failed to bind UDP port " + std::to_string(cfg.port);
			return false;
		}
		port = server->BoundPort();
		if(!inviteOnly)
			lanResponder.Start(kDefaultDiscoveryPort);
		if(brokerIpBuf[0] != '\0'){
			brokerClient.SetRawSender([this](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
				return server && server->SendRawDatagram(ip, p, data, len);
			});
			lastBrokerRegMs = 0;
		}
		serverRunning = true;
		lastEnvSyncMs = 0;
		statusBanner = "HOSTING ROOM " + server->RoomCode() + " ON UDP " + std::to_string(port) +
			" (FP " + FormatKeyFingerprintHex(server->ServerKeyFingerprint()) + " | Protocol v" +
			std::to_string(kProtocolVersion) + ")";
		return true;
	}

	void StopServer(bool stopLaunchedClients = true)
	{
		lanResponder.Stop();
		brokerClient.Stop();
		if(server){
			server->Stop();
			server.reset();
		}
		if(localBroker){
			localBroker->Stop();
			localBroker.reset();
		}
		serverRunning = false;
		size_t closedClients = 0;
		if(stopLaunchedClients && autoCloseLaunchedFlatClients){
			closedClients = TerminateLaunchedFlatClients(launchedFlatClients);
		}else{
			PruneExitedFlatClients(launchedFlatClients);
		}
		if(closedClients > 0){
			statusBanner = "Server stopped (closed " + std::to_string(closedClients) +
				" launched flat client" + (closedClients == 1 ? "" : "s") + ")";
		}else{
			statusBanner = "Server stopped (zero game data required)";
		}
	}

	void StepNetwork(double dtSec)
	{
		PruneExitedFlatClients(launchedFlatClients);
		const uint32_t nowMs = ClockMs();
		if(localBroker)
			localBroker->Poll(nowMs);
		if(!serverRunning || !server)
			return;

		server->Step(nowMs);
		if(lanResponder.IsRunning() && !server->IsInviteOnly()){
			const LanDiscoveryBeacon beacon = server->BuildDiscoveryBeacon();
			lanResponder.PollAndRespond(beacon);
			static uint32_t lastLanBeaconMs = 0;
			if(lastLanBeaconMs == 0u || nowMs - lastLanBeaconMs >= 1500u){
				lastLanBeaconMs = nowMs;
				lanResponder.BroadcastBeacon(beacon);
			}
		}
		if(brokerClient.IsRunning()){
			RawDatagram raw{};
			while(server->PopInterceptedRawDatagram(raw))
				brokerClient.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			brokerClient.Poll(nowMs);
			RoomPunchHintInfo hint{};
			while(brokerClient.PopPunchHint(hint)){
				for(int p = 0; p < 3; ++p)
					server->SendNatPunchTo(hint.clientPublicIp, hint.clientPublicPort);
			}
			if(brokerIpBuf[0] != '\0' && (lastBrokerRegMs == 0u || nowMs - lastBrokerRegMs >= 5000u)){
				lastBrokerRegMs = nowMs;
				brokerClient.SendRegister(
					brokerIpBuf, static_cast<uint16_t>(std::clamp(brokerPort, 1, 65535)),
					server->BuildDiscoveryBeacon(), brokerToken,
					/*publicListed=*/!server->IsInviteOnly(),
					/*hasPassword=*/server->HasLobbyPassword());
			}
		}

		if(advanceClock){
			// Authentic GTA III game clock: 1 real second = 1 game minute (1/60 hour).
			timeOfDayHour = std::fmod(timeOfDayHour + static_cast<float>(dtSec) / 60.0f, 24.0f);
		}
		if(lastEnvSyncMs == 0u || nowMs - lastEnvSyncMs >= 1000u){
			lastEnvSyncMs = nowMs;
			NetWorldEnvironmentSnapshot env{};
			const int totalMins = static_cast<int>(timeOfDayHour * 60.0f) % (24 * 60);
			env.gameHour = static_cast<uint8_t>(totalMins / 60);
			env.gameMinute = static_cast<uint8_t>(totalMins % 60);
			env.msPerGameMinute = advanceClock ? 1000u : 60000u;
			env.oldWeather = static_cast<int8_t>(weather);
			env.newWeather = static_cast<int8_t>(weather);
			env.forcedWeather = static_cast<int8_t>(weather);
			env.trafficLightPhaseMs = static_cast<uint16_t>(nowMs & 16383u);
			env.worldCyclePhaseMs = nowMs & 0x3FFFFu;
			if(unlockAllIslands){
				env.bridgePhaseMs = static_cast<uint16_t>(std::min<uint32_t>(nowMs & 0xFFFFu, 65534u));
				ComputeBridgeStateAndLiftFromPhase(env.bridgePhaseMs, env.bridgeState, env.bridgeLiftQ);
			}
			server->ServerUpdateWorldEnvironment(env, nowMs);
		}
	}

	void DrawUi()
	{
		const ImGuiIO &io = ImGui::GetIO();
		const float winW = std::max(800.0f, io.DisplaySize.x);
		const float winH = std::max(540.0f, io.DisplaySize.y);

		// Left Pane: Lobby Configuration & Controls (LovePad Parity)
		ImGui::SetNextWindowPos(ImVec2(14, 14), ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(430, winH - 28), ImGuiCond_Always);
		if(ImGui::Begin("Liberty City VR — Dedicated Server (V3 Data-Free)", nullptr,
		                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse)){
			ImGui::TextColored(serverRunning ? ImVec4(0.35f, 0.95f, 0.45f, 1.0f) : ImVec4(0.95f, 0.75f, 0.35f, 1.0f),
				"%s", statusBanner.c_str());
			ImGui::Text("Zero GTA III files required | Frame: %.2f ms", lastFrameMs);
			ImGui::Separator();

			if(!serverRunning){
				if(ImGui::Button("Start Dedicated Server", ImVec2(190, 28)))
					StartServer();
			}else{
				if(ImGui::Button("Stop Dedicated Server", ImVec2(190, 28)))
					StopServer();
			}
			ImGui::SameLine();
			if(ImGui::Button("Save Configuration", ImVec2(140, 28))){
				if(SaveNetStudioConfigFile(configPath, CaptureConfig()))
					statusBanner = "Saved config -> " + configPath;
				else
					statusBanner = "ERROR: Failed to save " + configPath;
			}

			ImGui::Separator();
			if(ImGui::CollapsingHeader("Lobby Settings (LovePad Parity)", ImGuiTreeNodeFlags_DefaultOpen)){
				if(serverRunning)
					ImGui::TextDisabled("Stop server to change lobby rules.");
				ImGui::InputText("Server Name", serverNameBuf, sizeof(serverNameBuf));
				ImGui::InputInt("UDP Port", &port);
				port = std::clamp(port, 0, 65535);
				ImGui::SliderInt("Max Players", &maxPlayers, 2, 32);

				static const char *kModeNames[kServerModeCount] = {
					"CO-OP SANDBOX", "WAVE SURVIVAL", "DEATHMATCH", "TEAM DEATHMATCH",
					"STASH THE CASH", "CAPTURE THE FLAG", "RAT RACE (KEEPAWAY)",
					"DOMINATION", "GTA RACE", "COPS N CROOKS", "STORY CO-OP (CAMPAIGN)"
				};
				if(ImGui::Combo("Game Mode", &modeIdx, kModeNames, kServerModeCount)){
					ApplySmartDefaultsForServerMode(kServerSelectableModes[std::clamp(modeIdx, 0, kServerModeCount - 1)]);
				}
				static const char *kEngineNames[2] = { "CLASSIC GTA III", "UPSTATE LIBERTY" };
				ImGui::Combo("Engine Variant", &engineVariantIdx, kEngineNames, 2);
				static const char *kWeaponNames[2] = { "STOCK GTA III", "TRI-PACK III" };
				ImGui::Combo("Weapon Table", &weaponVariantIdx, kWeaponNames, 2);
				ImGui::Combo("Spawn / Arena", &arenaIdx, kServerArenaLabels, kServerArenaCount);
				{
					const GameModeId baseMode = kServerSelectableModes[std::clamp(modeIdx, 0, kServerModeCount - 1)];
					if(baseMode == GameModeId::FreeRoamCoop || baseMode == GameModeId::StoryCoop){
						ImGui::Checkbox("Co-op Friendly Fire (Allow Player PvP)", &friendlyFire);
					}
					if(baseMode == GameModeId::StoryCoop){
						static const char *kCoopDiffNames[4] = { "CLASSIC (1.0x)", "CO-OP BALANCED", "HARD", "LIBERTY NIGHTMARE" };
						ImGui::Combo("Co-op Difficulty", &coopDifficultyIdx, kCoopDiffNames, 4);
						ImGui::SliderInt("Mission Shared Lives", &coopSharedLives, 0, 10);
					}
					if(baseMode == GameModeId::FenTy0_Deathmatch || baseMode == GameModeId::FenTy2_TeamDeathmatch){
						if(ImGui::Checkbox("Stealth Ruleset (Night/Fog + Hidden Radar/Tags + Silent Bat)", &stealthRuleset)){
							if(stealthRuleset){
								timeOfDayHour = 23.0f;
								weather = 3;
							}
						}
						ImGui::SliderInt("Kill Limit", &matchKillLimit, 5, 50);
					}
					if(IsPvpCombatMode(baseMode)){
						ImGui::SliderInt("Time Limit (min)", &matchTimeLimitMin, 1, 20);
						ImGui::SliderInt("Min Players to Start", &minPlayersToStart, 1, 16);
						if(baseMode == GameModeId::FenTy4_StashTheCash){
							if(objectiveTargetValue < 1000 || objectiveTargetValue > 10000) objectiveTargetValue = 2500;
							ImGui::SliderInt("Cash Target ($)", &objectiveTargetValue, 1000, 10000);
						}else if(baseMode == GameModeId::FenTy5_CaptureTheFlag){
							if(objectiveTargetValue < 1 || objectiveTargetValue > 10) objectiveTargetValue = 3;
							ImGui::SliderInt("Flag Captures", &objectiveTargetValue, 1, 10);
						}else if(baseMode == GameModeId::FenTy6_RatRace){
							if(objectiveTargetValue < 30 || objectiveTargetValue > 180) objectiveTargetValue = 60;
							ImGui::SliderInt("Rat Hold Target (sec)", &objectiveTargetValue, 30, 180);
						}else if(baseMode == GameModeId::FenTy7_Domination){
							if(objectiveTargetValue < 600 || objectiveTargetValue > 3600) objectiveTargetValue = 1800;
							ImGui::SliderInt("Domination Target Pts", &objectiveTargetValue, 600, 3600);
						}else if(baseMode == GameModeId::GtaRace){
							if(objectiveTargetValue < 1 || objectiveTargetValue > 5) objectiveTargetValue = 2;
							ImGui::SliderInt("Race Laps", &objectiveTargetValue, 1, 5);
							static const char *kRaceClassNames[kRaceVehicleClassCount] = {
								"Sports (Banshee)", "Muscle (Stallion)", "Mafia (Sentinel)",
								"Super (Cheetah)", "Offroad (Patriot)", "Chaos (Rhino)"
							};
							ImGui::Combo("Race Vehicle Class", &raceVehicleClassIdx, kRaceClassNames, int(kRaceVehicleClassCount));
						}else if(baseMode == GameModeId::CopsAndCrooks){
							ImGui::SliderInt("Rounds (Ties -> Bonus Final)", &matchTargetRounds, 1, 20);
							if(trafficIdx == 0)
								ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.25f, 1.0f),
									"Tip: Enable LOW/NORMAL traffic so respawned players can steal cars!");
						}
						if(IsTeamGameMode(baseMode))
							ImGui::Checkbox("Require Strict Even Teams (Off = |T0-T1| <= 1)", &requireStrictEvenTeams);
					}
				}

				static const char *kTrafficNames[3] = { "OFF", "LOW", "NORMAL (FULL NATIVE)" };
				ImGui::Combo("Ambient Traffic & Peds", &trafficIdx, kTrafficNames, 3);

				static const char *kWantedNames[3] = { "OFF", "PER-PLAYER (NATIVE)", "SHARED CO-OP" };
				ImGui::Combo("Wanted / Police", &wantedIdx, kWantedNames, 3);
				if(wantedIdx != 0){
					static const char *kStarLabels[6] = { "1 STAR", "2 STARS", "3 STARS", "4 STARS", "5 STARS", "6 STARS" };
					int starIdx = std::clamp(maxWantedStars - 1, 0, 5);
					if(ImGui::Combo("Max Wanted Level", &starIdx, kStarLabels, 6))
						maxWantedStars = starIdx + 1;
					ImGui::Checkbox("Allow 2*-6* Evasion Decay (Off = Strict GTA3)", &highStarEvasionDecay);
				}

				ImGui::Checkbox("Unlock All 3 Islands (Open Bridges & Tunnels)", &unlockAllIslands);
				ImGui::Checkbox("Allow Cheats in Multiplayer", &allowCheats);

				static const char *kVoiceNames[3] = { "OFF", "3D PROXIMITY", "TEAM RADIO" };
				ImGui::Combo("Voice Chat", &voiceIdx, kVoiceNames, 3);

				ImGui::InputText("Room Broker IP (optional)", brokerIpBuf, sizeof(brokerIpBuf));
				ImGui::InputInt("Broker Port", &brokerPort);
				brokerPort = std::clamp(brokerPort, 1, 65535);
				ImGui::Checkbox("Host Local Room Broker", &runLocalBroker);
			}

			ImGui::Separator();
			if(ImGui::CollapsingHeader("Access, Security & Server Ops", ImGuiTreeNodeFlags_DefaultOpen)){
				ImGui::InputText("Lobby Password", lobbyPasswordBuf, sizeof(lobbyPasswordBuf));
				ImGui::Checkbox("Invite-Only (Hide from LAN Discovery)", &inviteOnly);
				ImGui::InputInt("Idle Timeout (sec, 0=Off)", &idleTimeoutSec);
				idleTimeoutSec = std::clamp(idleTimeoutSec, 0, 7200);
				ImGui::InputInt("Max Packets/Sec per Peer", &maxPacketsPerSec);
				maxPacketsPerSec = std::clamp(maxPacketsPerSec, 60, 2000);
				ImGui::InputText("Ops Log File (JSONL)", adminLogFileBuf, sizeof(adminLogFileBuf));
				if(serverRunning && server){
					if(ImGui::Button("Hot-Reload Live Settings", ImVec2(230, 24))){
						server->HotReloadSettings(
							serverNameBuf, lobbyPasswordBuf, inviteOnly,
							static_cast<uint32_t>(idleTimeoutSec),
							static_cast<uint16_t>(maxPacketsPerSec),
							allowCheats, friendlyFire,
							static_cast<uint8_t>(std::clamp(maxWantedStars, 1, 6)),
							static_cast<uint16_t>(std::clamp(matchKillLimit, 5, 100)),
							static_cast<uint16_t>(std::clamp(matchTimeLimitMin, 1, 30) * 60),
							ClockMs());
						if(inviteOnly) lanResponder.Stop();
						else if(!lanResponder.IsRunning()) lanResponder.Start(kDefaultDiscoveryPort);
						statusBanner = "Hot-reloaded live server settings";
					}
				}
			}

			ImGui::Separator();
			if(ImGui::CollapsingHeader("Shared World Clock & Weather", ImGuiTreeNodeFlags_DefaultOpen)){
				ImGui::SliderFloat("Time of Day (h)", &timeOfDayHour, 0.0f, 23.95f, "%.2f h");
				ImGui::Checkbox("Advance Game Clock", &advanceClock);
				static const char *kWeathers[4] = { "Sunny", "Cloudy", "Rainy", "Foggy" };
				ImGui::Combo("Weather", &weather, kWeathers, 4);
			}

			ImGui::Separator();
			if(ImGui::CollapsingHeader("Multi-Instance Flatscreen Testing", ImGuiTreeNodeFlags_DefaultOpen)){
				ImGui::TextWrapped("Launch one or more stock re3 Flatscreen Clients to test multi-player sync, multi-island roaming, police, and vehicles alongside your VR headset.");
				ImGui::InputText("Next Client Name", launchClientNameBuf, sizeof(launchClientNameBuf));
				if(ImGui::Button("Launch Local Flatscreen Client", ImVec2(260, 28))){
					if(!serverRunning)
						StartServer();
					if(serverRunning){
						const std::string name = launchClientNameBuf[0] ? launchClientNameBuf : ("FlatTester" + std::to_string(launchedClientCounter));
						LaunchedFlatClient proc{};
						std::string msg;
						if(SpawnFlatscreenClientProcess(static_cast<uint16_t>(port), name, proc, msg)){
							launchedFlatClients.push_back(std::move(proc));
							++launchedClientCounter;
							std::snprintf(launchClientNameBuf, sizeof(launchClientNameBuf), "FlatTester%d", launchedClientCounter);
						}
						statusBanner = msg;
					}
				}
				ImGui::Checkbox("Exit launched flat clients when server stops/exits", &autoCloseLaunchedFlatClients);
				if(!launchedFlatClients.empty()){
					ImGui::Text("Launched flat clients running: %zu", launchedFlatClients.size());
					ImGui::SameLine();
					if(ImGui::SmallButton("Close All")){
						const size_t n = TerminateLaunchedFlatClients(launchedFlatClients);
						statusBanner = "Closed " + std::to_string(n) + " launched flat client" + (n == 1 ? "" : "s");
					}
				}
			}
		}
		ImGui::End();

		// Right Pane: Live Connected Players, Distributed Ownership Telemetry & 2D Liberty City Map
		const float rightX = 458.0f;
		const float rightW = std::max(340.0f, winW - rightX - 14.0f);
		ImGui::SetNextWindowPos(ImVec2(rightX, 14), ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(rightW, winH - 28), ImGuiCond_Always);
		if(ImGui::Begin("Live Distributed World Inspector", nullptr,
		                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse)){
			if(serverRunning && server){
				const TransportStats ts = server->GetTransportStats();
				size_t vehCount = 0, sessionVehCount = 0, pedCount = 0, copCount = 0;
				for(const auto &kv : server->Ownership().Entities()){
					const ManagedNetEntity &e = kv.second;
					if(e.kind == NetEntityKind::Vehicle){
						++vehCount;
						if(e.isSessionVehicle) ++sessionVehCount;
					}else if(e.kind == NetEntityKind::AmbientPed){
						++pedCount;
						if(e.pedType == static_cast<uint8_t>(AmbientPedKind::Cop)) ++copCount;
					}
				}

				ImGui::Text("Room Code: %s  |  UDP Port: %u  |  Players: %zu/%u",
					server->RoomCode().c_str(), unsigned(server->BoundPort()),
					server->ConnectedPlayerCount(), unsigned(server->Manifest().maxPlayers));
				const GameModeId activeMode = server->Manifest().mode;
				if(IsPvpCombatMode(activeMode) || activeMode == GameModeId::WaveSurvival){
					if(activeMode == GameModeId::WaveSurvival){
						const WaveState &ws = server->CurrentWaveState();
						ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.25f, 1.0f),
							"Mode: %s | Wave %u (%s) | Left: %u/%u | Lives: %u%s",
							GameModeDisplayName(activeMode), unsigned(ws.waveNumber),
							WaveFactionName(ws.faction), unsigned(ws.remainingAlive),
							unsigned(ws.totalEnemies), unsigned(ws.teamLivesRemaining),
							ws.teamWiped ? " [WIPED]" : (ws.intermission ? " [INTERMISSION]" : ""));
					}else if(IsObjectiveGameMode(activeMode)){
						const auto &ms = server->CurrentMatchState();
						const auto &os = server->CurrentObjectiveState();
						const std::string objStr = FormatObjectiveSummary(os, 0u, 0u);
						if(ms.phase == MatchPhase::WaitingForTeams){
							ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.25f, 1.0f),
								"Mode: %s | STAGING (%u/%u players | T0:%u T1:%u)",
								GameModeDisplayName(activeMode), unsigned(ms.connectedPlayers),
								unsigned(ms.minPlayersRequired), unsigned(ms.team0Count), unsigned(ms.team1Count));
						}else{
							ImGui::TextColored(ImVec4(0.40f, 0.88f, 1.0f, 1.0f),
								"Mode: %s | Round %u | %s%s",
								GameModeDisplayName(activeMode), unsigned(os.roundNumber),
								objStr.c_str(), os.roundEnded ? " [ROUND COMPLETE]" : "");
						}
					}else{
						const MatchLifecycleState &ms = server->CurrentMatchState();
						const char *phaseStr =
							ms.phase == MatchPhase::WaitingForTeams ? "WAITING FOR PLAYERS" :
							(ms.phase == MatchPhase::Countdown ? "COUNTDOWN" :
							(ms.phase == MatchPhase::PostMatch ? "POST-MATCH" : "ACTIVE"));
						ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.30f, 1.0f),
							"Mode: %s | Round %u [%s] | Players %u/%u | Timer: %u:%02u",
							GameModeDisplayName(activeMode), unsigned(ms.roundNumber), phaseStr,
							unsigned(ms.connectedPlayers), unsigned(ms.minPlayersRequired),
							unsigned(ms.remainingSec / 60u), unsigned(ms.remainingSec % 60u));
					}
					if(ImGui::Button("Restart Match / Next Round", ImVec2(205, 24))){
						server->RestartMatch(ClockMs());
						statusBanner = "Match restarted for next round";
					}
					if(IsPvpCombatMode(activeMode) && server->CurrentMatchState().phase == MatchPhase::WaitingForTeams){
						ImGui::SameLine();
						if(ImGui::Button("Force Start", ImVec2(110, 24))){
							server->ForceStartMatch(ClockMs());
							statusBanner = "Force-started match countdown";
						}
					}
					if(IsTeamGameMode(activeMode) && !IsCooperativeMode(activeMode)){
						ImGui::SameLine();
						if(ImGui::Button("Auto-Balance Teams", ImVec2(150, 24))){
							server->AutoBalanceTeams(ClockMs());
							statusBanner = "Teams auto-balanced";
						}
					}
				}
				ImGui::Text("Distributed Entities: %zu total  (%zu Veh [%zu session], %zu Peds [%zu cops])",
					server->Ownership().ActiveCount(), vehCount, sessionVehCount, pedCount, copCount);
				ImGui::Text("Transport: TX %llu pkts (%.1f KB)  |  RX %llu pkts (%.1f KB)",
					static_cast<unsigned long long>(ts.packetsSent), double(ts.bytesSent) / 1024.0,
					static_cast<unsigned long long>(ts.packetsReceived), double(ts.bytesReceived) / 1024.0);
				ImGui::Separator();

				ImGui::Text("Connected Players (Admin Roster):");
				const auto board = server->GetScoreboard();
				const auto peerInfos = server->GetConnectedPeerInfos(ClockMs());
				if(board.empty()){
					ImGui::TextDisabled("  No players connected yet. Join from VR LovePad or click 'Launch Local Flatscreen Client'.");
				}else{
					for(const auto &row : board){
						NetVrRigSnapshot rig{};
						const bool hasRig = server->GetLatestPlayerRig(row.playerId, rig);
						const HostTier tier = server->GetPlayerHostTier(row.playerId);
						const ConnectedPeerAdminInfo *adminInfo = nullptr;
						for(const auto &pi : peerInfos){
							if(pi.playerId == row.playerId){ adminInfo = &pi; break; }
						}
						if(hasRig){
							ImGui::Text("  P%u %-14s [%s] HP:%3u %s %u pps idle:%us",
								unsigned(row.playerId), row.name.c_str(), HostTierName(tier),
								unsigned(row.health),
								rig.inVehicle ? (rig.vehicleSeat == 0 ? "DRV" : "PAX") : "FOOT",
								adminInfo ? unsigned(adminInfo->packetsPerSec) : 0u,
								adminInfo ? unsigned(adminInfo->idleSec) : 0u);
						}else{
							ImGui::Text("  P%u %-14s [%s] HP:%3u (connecting)",
								unsigned(row.playerId), row.name.c_str(), HostTierName(tier), unsigned(row.health));
						}
						ImGui::SameLine();
						char kBtn[32], bBtn[32];
						std::snprintf(kBtn, sizeof(kBtn), "Kick##k%u", unsigned(row.playerId));
						std::snprintf(bBtn, sizeof(bBtn), "Ban##b%u", unsigned(row.playerId));
						if(ImGui::SmallButton(kBtn)){
							server->KickPlayer(row.playerId, "Admin kick");
							statusBanner = "Kicked P" + std::to_string(unsigned(row.playerId));
						}
						ImGui::SameLine();
						if(ImGui::SmallButton(bBtn)){
							server->BanPlayer(row.playerId, "Admin ban");
							statusBanner = "Banned P" + std::to_string(unsigned(row.playerId));
						}
					}
				}
				if(ImGui::CollapsingHeader("IP Bans & Structured Ops Log")){
					ImGui::InputText("Ban IPv4", banIpInputBuf, sizeof(banIpInputBuf));
					ImGui::SameLine();
					if(ImGui::SmallButton("Add Ban") && banIpInputBuf[0] != '\0'){
						server->BanIp(banIpInputBuf);
						banIpInputBuf[0] = '\0';
					}
					const auto bans = server->BannedIps();
					for(const auto &bip : bans){
						ImGui::Text("  Banned: %s", bip.c_str());
						ImGui::SameLine();
						std::string ub = "Unban##" + bip;
						if(ImGui::SmallButton(ub.c_str()))
							server->UnbanIp(bip);
					}
					ImGui::Separator();
					const auto &logs = server->OpsLog().Entries();
					const size_t startIdx = (logs.size() > 8u) ? (logs.size() - 8u) : 0u;
					for(size_t li = startIdx; li < logs.size(); ++li)
						ImGui::TextWrapped("%s", ServerOpsLog::FormatLine(logs[li]).c_str());
				}

				ImGui::Separator();
				const bool isUpstateMap = (server->Manifest().engine == EngineVariant::Upstate);
				const ServerWireframeMap::MapDataset *wireframe = nullptr;
				bool wireframeFallbackToClassic = false;
				if(isUpstateMap){
					if(ServerWireframeMap::kHasUpstateWireframe){
						wireframe = &ServerWireframeMap::kUpstateWireframe;
					}else if(ServerWireframeMap::kHasStockWireframe){
						wireframe = &ServerWireframeMap::kStockWireframe;
						wireframeFallbackToClassic = true;
					}
				}else if(ServerWireframeMap::kHasStockWireframe){
					wireframe = &ServerWireframeMap::kStockWireframe;
				}

				ImGui::Text("2D Liberty City Live Ownership Map (%s | Green=Players, Cyan=Vehicles, Amber=Peds, Blue=Cops)",
					isUpstateMap ? "Upstate Liberty" : "Classic GTA III");
				if(wireframe && wireframe->roadCount > 0u){
					ImGui::SameLine();
					ImGui::Checkbox("Roads", &showWireframeRoads);
				}

				const ImVec2 avail = ImGui::GetContentRegionAvail();
				const float mapSize = std::max(220.0f, std::min(avail.x - 8.0f, avail.y - 8.0f));
				const ImVec2 origin = ImGui::GetCursorScreenPos();
				const ImVec2 mapMax(origin.x + mapSize, origin.y + mapSize);
				ImDrawList *dl = ImGui::GetWindowDrawList();
				dl->AddRectFilled(origin, mapMax, IM_COL32(12, 20, 32, 255), 4.0f);

				// Map world [-2000..+2000] x [-2000..+2000] onto square canvas (matches GTA III / Upstate radar bounds).
				constexpr float kMapHalfSpan = 2000.0f;
				constexpr float kMapFullSpan = 4000.0f;
				auto toCanvas = [&](float wx, float wy) -> ImVec2 {
					const float nx = std::clamp((wx + kMapHalfSpan) / kMapFullSpan, 0.0f, 1.0f);
					const float ny = std::clamp(1.0f - (wy + kMapHalfSpan) / kMapFullSpan, 0.0f, 1.0f);
					return ImVec2(origin.x + nx * mapSize, origin.y + ny * mapSize);
				};

				dl->PushClipRect(origin, mapMax, true);

				// Subtle 1000m world coordinate grid.
				const ImU32 gridCol = IM_COL32(34, 54, 80, 65);
				for(float g = -1000.0f; g <= 1000.0f; g += 1000.0f){
					dl->AddLine(toCanvas(g, -kMapHalfSpan), toCanvas(g, kMapHalfSpan), gridCol, 1.0f);
					dl->AddLine(toCanvas(-kMapHalfSpan, g), toCanvas(kMapHalfSpan, g), gridCol, 1.0f);
				}

				// Draw build-time baked wireframe roads and island/bridge coastlines (zero runtime game data).
				if(wireframe && wireframe->points){
					auto drawPolylines = [&](const ServerWireframeMap::MapPolyline *polys, uint32_t count, ImU32 col, float thickness) {
						if(!polys || count == 0u) return;
						for(uint32_t i = 0; i < count; ++i){
							const auto &pl = polys[i];
							if(pl.count < 2u || pl.offset + pl.count > wireframe->pointCount) continue;
							mapPolyScratch.resize(pl.count);
							for(uint16_t k = 0; k < pl.count; ++k){
								const auto &wp = wireframe->points[pl.offset + k];
								mapPolyScratch[k] = toCanvas(static_cast<float>(wp.x), static_cast<float>(wp.y));
							}
							dl->AddPolyline(mapPolyScratch.data(), static_cast<int>(pl.count), col, pl.closed != 0u, thickness);
						}
					};
					if(showWireframeRoads)
						drawPolylines(wireframe->roads, wireframe->roadCount, IM_COL32(52, 118, 152, 165), 1.0f);
					drawPolylines(wireframe->coastlines, wireframe->coastlineCount, IM_COL32(95, 190, 240, 225), 1.5f);
				}

				// Draw subtle island region labels.
				dl->AddText(toCanvas(-1420.0f, -260.0f), IM_COL32(110, 155, 195, 155), "SHORESIDE");
				dl->AddText(toCanvas(-120.0f, -1380.0f), IM_COL32(110, 155, 195, 155), "STAUNTON");
				dl->AddText(toCanvas(860.0f, -1120.0f), IM_COL32(110, 155, 195, 155), "PORTLAND");
				if(isUpstateMap)
					dl->AddText(toCanvas(-180.0f, 1480.0f), IM_COL32(110, 155, 195, 155), "UPSTATE");
				if(wireframeFallbackToClassic)
					dl->AddText(ImVec2(origin.x + 8.0f, mapMax.y - 18.0f), IM_COL32(180, 165, 110, 190),
						"Upstate wireframe not included in this build (showing Classic)");

				for(const auto &kv : server->Ownership().Entities()){
					const ManagedNetEntity &e = kv.second;
					const ImVec2 pt = toCanvas(e.position.x, e.position.y);
					if(e.kind == NetEntityKind::Vehicle){
						const ImU32 col = e.isSessionVehicle ? IM_COL32(80, 240, 255, 255) : IM_COL32(70, 185, 220, 200);
						dl->AddRectFilled(ImVec2(pt.x - 2.5f, pt.y - 2.5f), ImVec2(pt.x + 2.5f, pt.y + 2.5f), col);
					}else if(e.kind == NetEntityKind::AmbientPed){
						const ImU32 col = (e.pedType == static_cast<uint8_t>(AmbientPedKind::Cop))
							? IM_COL32(90, 145, 255, 255)
							: IM_COL32(235, 185, 70, 180);
						dl->AddCircleFilled(pt, 2.0f, col);
					}
				}
				for(const auto &row : board){
					NetVrRigSnapshot rig{};
					if(!server->GetLatestPlayerRig(row.playerId, rig))
						continue;
					const ImVec2 pt = toCanvas(rig.rootPos.x, rig.rootPos.y);
					dl->AddCircleFilled(pt, 5.0f, IM_COL32(75, 255, 110, 255));
					dl->AddCircle(pt, 160.0f / kMapFullSpan * mapSize, IM_COL32(75, 255, 110, 75));
					char lbl[32];
					std::snprintf(lbl, sizeof(lbl), "P%u %s", unsigned(row.playerId), row.name.c_str());
					dl->AddText(ImVec2(pt.x + 7.0f, pt.y - 6.0f), IM_COL32(220, 255, 225, 255), lbl);
				}
				dl->PopClipRect();
				dl->AddRect(origin, mapMax, IM_COL32(70, 95, 130, 255), 4.0f);
				ImGui::Dummy(ImVec2(mapSize, mapSize));
			}else{
				ImGui::TextDisabled("Start the dedicated server on the left to inspect connected players and distributed entities.");
			}
		}
		ImGui::End();
	}
};

static ServerUiState *gServerUi = nullptr;
static void DrawServerUiCallback()
{
	if(gServerUi != nullptr)
		gServerUi->DrawUi();
}

} // namespace

int Run(const StartupOptions &opts)
{
	if(opts.selfTest)
		return RunSelfTest();

	std::signal(SIGINT, OnSignal);
	std::signal(SIGTERM, OnSignal);

	ServerUiState st{};
	st.configPath = opts.configPath.empty()
		? (ExecutableDir() / "libertyvr_server.ini").string()
		: opts.configPath;

	NetStudioSavedConfig savedCfg{};
	const bool loadedConfig = LoadNetStudioConfigFile(st.configPath, savedCfg);
	st.ApplyConfig(savedCfg);
	if(!loadedConfig){
		// Default engine variant from local install capability + Upstate enable marker
		// (missing pcvr-mod-capabilities.txt or upstate-liberty/0 defaults to stock Classic).
		const auto appDir = ExecutableDir();
		if(questpackage::UpstateCapabilityEnabled(appDir)){
			try {
				std::string data, user;
				pcvrstartup::Defaults(appDir, data, user);
				if(!data.empty() && questpackage::Enabled(data))
					st.engineVariantIdx = 1;
			}catch(const std::exception &){}
		}
	}
	if(opts.engineVariant == 0 || opts.engineVariant == 1)
		st.engineVariantIdx = opts.engineVariant;
	if(!opts.serverName.empty() && opts.serverName != "LCVR Dedicated Server")
		std::snprintf(st.serverNameBuf, sizeof(st.serverNameBuf), "%s", opts.serverName.c_str());
	if(opts.portExplicit)
		st.port = opts.port;
	if(opts.maxPlayers >= 2 && opts.maxPlayers <= 32)
		st.maxPlayers = opts.maxPlayers;
	if(opts.enableBroker){
		st.runLocalBroker = true;
		st.brokerPort = opts.brokerPort;
	}
	std::snprintf(st.launchClientNameBuf, sizeof(st.launchClientNameBuf), "FlatTester1");

	// Pure headless CLI mode: zero SDL/Vulkan/GPU initialization!
	if(opts.headless || opts.brokerOnly){
		if(opts.brokerOnly){
			NetRoomBroker broker;
			if(!broker.Start(opts.brokerPort)){
				std::fprintf(stderr, "Failed to bind room broker on UDP port %u\n", unsigned(opts.brokerPort));
				return 1;
			}
			std::printf("Liberty City VR Room Broker listening on UDP %u\n", unsigned(broker.BoundPort()));
			uint64_t ticks = 0;
			const auto t0 = Clock::now();
			while(!gStopSignal.load(std::memory_order_relaxed)){
				const uint32_t nowMs = static_cast<uint32_t>(
					std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
				broker.Poll(nowMs);
				++ticks;
				if(opts.maxTicks > 0 && ticks >= opts.maxTicks)
					break;
				std::this_thread::sleep_for(std::chrono::milliseconds(16));
			}
			broker.Stop();
			return 0;
		}

		if(!st.StartServer()){
			std::fprintf(stderr, "%s\n", st.statusBanner.c_str());
			return 1;
		}
		std::printf("Liberty City VR V3 Headless Server started | Room=%s | UDP=%u | Protocol=v%u | MaxPlayers=%d\n",
			st.server->RoomCode().c_str(), unsigned(st.server->BoundPort()),
			unsigned(kProtocolVersion), st.maxPlayers);
		uint64_t ticks = 0;
		auto prev = Clock::now();
		while(!gStopSignal.load(std::memory_order_relaxed)){
			const auto now = Clock::now();
			const double dt = std::clamp(std::chrono::duration<double>(now - prev).count(), 0.001, 0.1);
			prev = now;
			st.StepNetwork(dt);
			++ticks;
			if(opts.maxTicks > 0 && ticks >= opts.maxTicks)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(16));
		}
		st.StopServer();
		return 0;
	}

	// Lightweight GUI Control Panel mode (SDL3 + minimal Vulkan backdrop + ImGui, zero re3).
	if(!Desktop::Open(ExecutableDir().string())){
		std::fprintf(stderr, "Failed to open desktop window for libertyvr-server\n");
		return 1;
	}

	MinimalPanelVulkan gpu;
	gServerUi = &st;
	try {
		auto &o = Desktop::Settings();
		o.panel = true;
		o.statistics = false;
		o.capture = false;
		o.fitSource = false;
		o.vsync = true;
		o.sideBySide = false;

		SDL_Window *win = static_cast<SDL_Window *>(Desktop::WindowHandle());
		SDL_SetWindowResizable(win, true);
		SDL_SetWindowTitle(win, "Liberty City VR — Dedicated Server (V3 Data-Free)");
		SDL_MaximizeWindow(win);

		gpu.Open();
		Desktop::SetToolUi(DrawServerUiCallback);

		if(opts.autoStart)
			st.StartServer();

		auto prev = Clock::now();
		uint64_t ticks = 0;
		while(!Desktop::QuitRequested() && !gStopSignal.load(std::memory_order_relaxed)){
			const auto frameStart = Clock::now();
			const double dt = std::clamp(std::chrono::duration<double>(frameStart - prev).count(), 0.001, 0.1);
			prev = frameStart;

			Desktop::Pump();
			st.StepNetwork(dt);
			Desktop::BeginUi();
			Desktop::Present(gpu.backdropImage, gpu.backdropView, 16, 16, 0.0f, 2);
			Desktop::EndUi();

			st.lastFrameMs = std::chrono::duration<double, std::milli>(Clock::now() - frameStart).count();
			++ticks;
			if(opts.maxTicks > 0 && ticks >= opts.maxTicks)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(12));
		}

		st.StopServer();
		Desktop::SetToolUi(nullptr);
		gpu.Close();
		Desktop::Close();
		gServerUi = nullptr;
		return 0;
	}catch(const std::exception &ex){
		std::fprintf(stderr, "libertyvr-server error: %s\n", ex.what());
		st.StopServer();
		Desktop::SetToolUi(nullptr);
		gpu.Close();
		Desktop::Close();
		gServerUi = nullptr;
		return 1;
	}
}

} // namespace ServerPanel
