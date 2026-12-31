#include "common.h"
#include "FlatClientApp.h"
#include "FlatOverlaySettings.h"
#include "DebugVulkan.h"
#include "DesktopMirror.h"
#include "RenderDebugCore.h"
#include "RendererSettings.h"
#include "VrWorldLod.h"
#include "android.h"
#include "platform_desktop.h"
#include "WorldSession.h"
#include "QuestUpstate.h"
#include "QuestPagerInbox.h"
#include "NetGameSession.h"
#include "NetMatchRules.h"
#include "NetMultiplayerMenuModel.h"
#include "NetObjectiveModes.h"
#include "client/FlatVrRigInput.h"
#include "XrMath.h"
#include "xr_vulkan_session.h"
#include "vulkan/rwvk.h"
#include "DesktopIm2D.h"
#include "imgui.h"

#include "Camera.h"
#include "CutsceneMgr.h"
#include "Directory.h"
#include "DMAudio.h"
#include "Draw.h"
#include "Font.h"
#include "Frontend.h"
#include "Game.h"
#include "Heli.h"
#include "Hud.h"
#include "Lights.h"
#include "platform.h"
#include "crossplatform.h"
#include "main.h"
#include "ModelIndices.h"
#include "Pad.h"
#include "PathFind.h"
#include "Ped.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "PointLights.h"
#include "Pools.h"
#include "Radar.h"
#include "Renderer.h"
#include "Script.h"
#include "Sprite2d.h"
#include "Streaming.h"
#include "Timecycle.h"
#include "Timer.h"
#include "Vehicle.h"
#include "Wanted.h"
#include "Weapon.h"
#include "WeaponInfo.h"
#include "World.h"
#include "Zones.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern bool DoRWStuffStartOfFrame_Horizon(int16, int16, int16, int16, int16, int16, int16);
extern void RenderScene();
extern void RenderEffects();
extern void Render2dStuff();
extern void Render2dStuffAfterFade();
extern void DoFade();
extern void DefinedState();

namespace RenderDebug {
extern long long sessionTime;
extern xrvk::GraphicsContext sessionGraphics;
}

namespace FlatClient {
namespace {

using namespace lcvr::net;
using Clock = std::chrono::steady_clock;

struct FlatRenderTarget {
	VkDevice device = VK_NULL_HANDLE;
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkImageView arrayView = VK_NULL_HANDLE;
	VkImageView layerView[2]{ VK_NULL_HANDLE, VK_NULL_HANDLE };
	uint32_t width = 0;
	uint32_t height = 0;

	bool Create(const androidgame::VulkanContext &ctx)
	{
		Destroy();
		device = ctx.device;
		width = ctx.width;
		height = ctx.height;

		VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		ci.imageType = VK_IMAGE_TYPE_2D;
		ci.format = ctx.colourFormat;
		ci.extent = { width, height, 1 };
		ci.mipLevels = 1;
		ci.arrayLayers = 2;
		ci.samples = VK_SAMPLE_COUNT_1_BIT;
		ci.tiling = VK_IMAGE_TILING_OPTIMAL;
		ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		if(vkCreateImage(device, &ci, nullptr, &image) != VK_SUCCESS)
			return false;

		VkMemoryRequirements req{};
		vkGetImageMemoryRequirements(device, image, &req);
		VkPhysicalDeviceMemoryProperties mp{};
		vkGetPhysicalDeviceMemoryProperties(ctx.physicalDevice, &mp);
		uint32_t memType = UINT32_MAX;
		for(uint32_t i = 0; i < mp.memoryTypeCount; ++i){
			if((req.memoryTypeBits & (1u << i)) &&
			   (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){
				memType = i;
				break;
			}
		}
		if(memType == UINT32_MAX){
			Destroy();
			return false;
		}
		VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		ai.allocationSize = req.size;
		ai.memoryTypeIndex = memType;
		if(vkAllocateMemory(device, &ai, nullptr, &memory) != VK_SUCCESS ||
		   vkBindImageMemory(device, image, memory, 0) != VK_SUCCESS){
			Destroy();
			return false;
		}

		VkImageViewCreateInfo av{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		av.image = image;
		av.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
		av.format = ctx.colourFormat;
		av.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 };
		if(vkCreateImageView(device, &av, nullptr, &arrayView) != VK_SUCCESS){
			Destroy();
			return false;
		}
		for(uint32_t layer = 0; layer < 2; ++layer){
			VkImageViewCreateInfo lv = av;
			lv.viewType = VK_IMAGE_VIEW_TYPE_2D;
			lv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1 };
			if(vkCreateImageView(device, &lv, nullptr, &layerView[layer]) != VK_SUCCESS){
				Destroy();
				return false;
			}
		}
		return true;
	}

	void Destroy()
	{
		if(device != VK_NULL_HANDLE){
			vkDeviceWaitIdle(device);
			for(int i = 0; i < 2; ++i){
				if(layerView[i] != VK_NULL_HANDLE){
					vkDestroyImageView(device, layerView[i], nullptr);
					layerView[i] = VK_NULL_HANDLE;
				}
			}
			if(arrayView != VK_NULL_HANDLE){
				vkDestroyImageView(device, arrayView, nullptr);
				arrayView = VK_NULL_HANDLE;
			}
			if(image != VK_NULL_HANDLE){
				vkDestroyImage(device, image, nullptr);
				image = VK_NULL_HANDLE;
			}
			if(memory != VK_NULL_HANDLE){
				vkFreeMemory(device, memory, nullptr);
				memory = VK_NULL_HANDLE;
			}
			device = VK_NULL_HANDLE;
		}
	}

	~FlatRenderTarget() { Destroy(); }
};

struct ActiveFlatCamera {
	CVector pos{ 892.75f, -425.75f, 17.0f };
	CVector right{ 1.0f, 0.0f, 0.0f };
	CVector forward{ 0.0f, 1.0f, 0.0f };
	CVector up{ 0.0f, 0.0f, 1.0f };
	float fovDeg = 70.0f;
	int width = 1280;
	int height = 720;
};

void ApplyVulkanMonoscopicProjection(const ActiveFlatCamera &cam, float viewWindowX,
                                     float viewWindowY, float nearClip, float farClip)
{
	rw::vulkan::setFirstPersonAnchor(nullptr, 0, 0, 0);
	rw::vulkan::clearFirstPersonEyePoses();
	float origin[3] = {}, identity[4] = { 0, 0, 0, 1 };
	rw::vulkan::setHeadPose(origin, 0, identity);
	XrMath::Mat4 vp[2];
	const float half = float(double(cam.fovDeg) * 3.141592653589793 / 360.0);
	const float vertical = std::atan(std::tan(half) * float(cam.height) / float(std::max(1, cam.width)));
	const XrFovf xrFov{ -half, half, vertical, -vertical };
	for(int i = 0; i < 2; ++i){
		XrPosef pose{};
		pose.orientation.w = 1.0f;
		vp[i] = XrMath::multiply(
			XrMath::projectionFromFov(xrFov, nearClip, farClip),
			XrMath::viewFromPose(pose));
	}
	rw::vulkan::setStereoViewProjection(vp[0].m, vp[1].m);
	rw::vulkan::setSgsrHorizontalFovDegrees(cam.fovDeg);
	const int screenW = RsGlobal.width > 0 ? RsGlobal.width : cam.width;
	const int screenH = RsGlobal.height > 0 ? RsGlobal.height : cam.height;
	float im2dWorld[16];
	float im2dOrigin[3];
	float im2dDist = 2.0f;
	DesktopIm2D::BuildTransformFromViewWindow(
		viewWindowX, viewWindowY, screenW, screenH, im2dWorld, im2dOrigin, im2dDist);
	rw::vulkan::setIm2DTransform(im2dWorld, im2dDist, im2dOrigin);
	rw::vulkan::setLoadingScreenPlane(im2dWorld, float(screenW), float(screenH), true);
}

void ApplyMonoscopicCameraPose(const ActiveFlatCamera &cam, float nearClip, float farClip)
{
	TheCamera.GetMatrix().GetRight() = -cam.right;
	TheCamera.GetMatrix().GetForward() = cam.forward;
	TheCamera.GetMatrix().GetUp() = cam.up;
	TheCamera.GetMatrix().GetPosition() = cam.pos;
	TheCamera.m_vecGameCamPos = cam.pos;
	TheCamera.Cams[TheCamera.ActiveCam].Source = cam.pos;
	TheCamera.Cams[TheCamera.ActiveCam].Front = cam.forward;
	TheCamera.Cams[TheCamera.ActiveCam].Up = cam.up;
	TheCamera.Cams[TheCamera.ActiveCam].FOV = cam.fovDeg;
	CDraw::SetFOV(cam.fovDeg);
	CDraw::SetAspectRatio(float(cam.width) / float(std::max(1, cam.height)));
	TheCamera.CalculateDerivedValues();

	const float viewWindowX = float(std::tan(double(cam.fovDeg) * 3.141592653589793 / 360.0));
	const float viewWindowY = float(double(viewWindowX) * double(cam.height) / double(std::max(1, cam.width)));

	if(Scene.camera != nil){
		RwFrame *frame = RwCameraGetFrame(Scene.camera);
		RwMatrix *matrix = RwFrameGetMatrix(frame);
		*RwMatrixGetPos(matrix) = cam.pos;
		*RwMatrixGetAt(matrix) = cam.forward;
		*RwMatrixGetUp(matrix) = cam.up;
		*RwMatrixGetRight(matrix) = -cam.right;
		RwMatrixUpdate(matrix);
		RwFrameUpdateObjects(frame);
		RwCameraSetNearClipPlane(Scene.camera, nearClip);
		RwCameraSetFarClipPlane(Scene.camera, farClip);
		RwCameraSetFogDistance(Scene.camera, std::min(farClip, CTimeCycle::GetFogStart()));
		CDraw::SetNearClipZ(nearClip);
		CDraw::SetFarClipZ(farClip);
		RwV2d window = { viewWindowX, viewWindowY };
		RwCameraSetViewWindow(Scene.camera, &window);
	}

	ApplyVulkanMonoscopicProjection(cam, viewWindowX, viewWindowY, nearClip, farClip);
}

struct FlatLoadingBridge {
	FlatRenderTarget *target = nullptr;
	bool inMainFrame = false;
	bool inLoadingFrame = false;
	bool allowLoadingScreens = true;
};
static FlatLoadingBridge gFlatLoading{};

static bool BeginFlatLoadingFrame()
{
	if(!gFlatLoading.target || !gFlatLoading.allowLoadingScreens ||
	   gFlatLoading.inMainFrame || gFlatLoading.inLoadingFrame)
		return false;
	Desktop::Pump();
	ActiveFlatCamera loadCam{};
	loadCam.fovDeg = 70.0f;
	loadCam.width = static_cast<int>(gFlatLoading.target->width);
	loadCam.height = static_cast<int>(gFlatLoading.target->height);
	const float viewWindowX = float(std::tan(double(loadCam.fovDeg) * 3.141592653589793 / 360.0));
	const float viewWindowY = float(double(viewWindowX) * double(loadCam.height) / double(std::max(1, loadCam.width)));
	ApplyVulkanMonoscopicProjection(loadCam, viewWindowX, viewWindowY, 0.12f, 1500.0f);
	if(!rw::vulkan::beginFrame(gFlatLoading.target->image, gFlatLoading.target->layerView[0]))
		return false;
	rw::vulkan::setClearColour(0, 0, 0);
	rw::vulkan::setPostFx(0, 0, 0, 0, 0, 1.0f);
	rw::vulkan::setIm2DSafeAreaScale(1.0f);
	gFlatLoading.inLoadingFrame = true;
	return true;
}

static void PresentFlatLoadingFrame()
{
	if(!gFlatLoading.inLoadingFrame || !gFlatLoading.target)
		return;
	gFlatLoading.inLoadingFrame = false;
	rw::vulkan::endFrame();
	Desktop::Settings().sideBySide = false;
	Desktop::Settings().eye = 0;
	Desktop::Present(gFlatLoading.target->image, gFlatLoading.target->arrayView,
	                 gFlatLoading.target->width, gFlatLoading.target->height, 0.0f, 2);
}

bool ProjectWorldToScreen(const ActiveFlatCamera &cam, const Vec3 &worldPos,
                          const Desktop::Picture &pic, ImVec2 &outScreen)
{
	const float dx = worldPos.x - cam.pos.x;
	const float dy = worldPos.y - cam.pos.y;
	const float dz = worldPos.z - cam.pos.z;
	const float depth = dx * cam.forward.x + dy * cam.forward.y + dz * cam.forward.z;
	if(depth <= 0.35f || depth > 220.0f)
		return false;
	const float rx = dx * cam.right.x + dy * cam.right.y + dz * cam.right.z;
	const float ry = dx * cam.up.x + dy * cam.up.y + dz * cam.up.z;
	const float tanHalfH = std::tan(cam.fovDeg * 0.5f * 3.14159265f / 180.0f);
	const float tanHalfV = tanHalfH * float(cam.height) / float(std::max(1, cam.width));
	const float ndcX = rx / (depth * tanHalfH);
	const float ndcY = ry / (depth * tanHalfV);
	if(ndcX < -1.05f || ndcX > 1.05f || ndcY < -1.05f || ndcY > 1.05f)
		return false;
	const float u = 0.5f + 0.5f * ndcX;
	const float v = 0.5f - 0.5f * ndcY;
	outScreen = ImVec2(pic.x + u * pic.width, pic.y + v * pic.height);
	return true;
}

void GiveStarterTestWeapons(CPlayerPed *player)
{
	if(player == nil || player->m_rwObject == nil) return;
	struct WepInit { eWeaponType type; int32 ammo; };
	static constexpr WepInit kLoadout[] = {
		{ WEAPONTYPE_BASEBALLBAT,    1 },
		{ WEAPONTYPE_COLT45,         180 },
		{ WEAPONTYPE_UZI,            250 },
		{ WEAPONTYPE_SHOTGUN,        60 },
		{ WEAPONTYPE_AK47,           240 },
		{ WEAPONTYPE_M16,            240 },
		{ WEAPONTYPE_SNIPERRIFLE,    40 },
		{ WEAPONTYPE_ROCKETLAUNCHER, 12 },
		{ WEAPONTYPE_FLAMETHROWER,   150 },
		{ WEAPONTYPE_MOLOTOV,        12 },
		{ WEAPONTYPE_GRENADE,        12 },
	};
	for(const auto &w : kLoadout){
		const CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(w.type);
		if(wi != nil && wi->m_nModelId > 0 && !CStreaming::HasModelLoaded(wi->m_nModelId))
			CStreaming::RequestModel(wi->m_nModelId, STREAMFLAGS_DONT_REMOVE);
	}
	CStreaming::LoadAllRequestedModels(false);
	for(const auto &w : kLoadout){
		player->GiveWeapon(w.type, w.ammo);
	}
	player->SetCurrentWeapon(WEAPONTYPE_COLT45);
}

CVehicle *FindNearestVehicleForPlayer(const CVector &playerPos, float maxDist,
                                      bool &outRightSide, bool &outRearHalf)
{
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool == nil) return nil;
	CVehicle *best = nil;
	float bestDistSq = maxDist * maxDist;
	for(int32 i = vPool->GetSize() - 1; i >= 0; --i){
		CVehicle *v = vPool->GetSlot(i);
		if(v == nil || v->GetStatus() == STATUS_WRECKED)
			continue;
		const CVector d = playerPos - v->GetPosition();
		const float dSq = d.MagnitudeSqr();
		if(dSq < bestDistSq){
			bestDistSq = dSq;
			best = v;
		}
	}
	if(best != nil){
		const CVector rel = playerPos - best->GetPosition();
		outRightSide = DotProduct(rel, best->GetRight()) >= 0.0f;
		bool hasRearSeats = false;
		if(best->IsCar()){
			const CAutomobile *car = static_cast<const CAutomobile *>(best);
			hasRearSeats =
				car->m_aCarNodes[CAR_DOOR_LR] != nil &&
				car->m_aCarNodes[CAR_DOOR_RR] != nil &&
				CVehicleModelInfo::GetMaximumNumberOfPassengersFromNumberOfDoors(best->GetModelIndex()) >= 3;
		}
		outRearHalf = hasRearSeats && (DotProduct(rel, best->GetForward()) < 0.0f);
	}
	return best;
}

struct FlatClientState {
	StartupOptions opts;
	char hostIpBuf[64]{};
	int port = kDefaultGamePort;
	char playerNameBuf[32]{};
	char roomCodeBuf[24]{};
	char joinPasswordBuf[36]{};
	char brokerIpBuf[64]{};
	int brokerPort = kDefaultBrokerPort;

	bool showConnectPanel = true;
	OverlaySettings overlays{};
	std::filesystem::path overlaySettingsPath;
	bool firstPersonView = false; // Stock 3rd-person by default so Claude & weapons are visible!
	bool spectatorMode = false;   // F2: Free-Fly Spectator & 3D Entity-Owner Inspector
	bool noclipFlyMode = false;   // N: No-Clip + Free Fly for rapid cross-island testing
	bool prevNoclipFlyMode = false;
	int32 noclipVehPoolRef = -1;
	bool mouseCaptured = false;
	bool crouchToggled = false;
	bool invulnerableCheat = false;
	bool carInvincibleCheat = false;
	int32 invincibleVehPoolRef = -1;
	FlatHandMode handMode = FlatHandMode::RightHand;

	float lookYaw = 0.0f;
	float lookPitch = -0.10f;
	CVector spectatorPos{ 892.75f, -425.75f, 24.0f };
	float spectatorYaw = 0.0f;
	float spectatorPitch = -0.25f;
	ActiveFlatCamera activeCam{};

	uint32_t lastFireMs = 0;
	bool prevTab = false;
	bool prevF1 = false;
	bool prevF2 = false;
	bool prevKeyV = false;
	bool prevKeyH = false;
	bool prevKeyC = false;
	bool prevKeyG = false;
	bool prevKeyF = false;
	bool prevKeyP = false;
	bool prevKeyN = false;
	bool prevKeyR = false;
	bool prevKeyM = false;
	bool prevFKeys[7]{};
	bool prevNumKeys[10]{};
	bool starterWeaponsGiven = false;
	uint8_t prevWbState = WBSTATE_PLAYING;
	std::string pagerToastText;
	uint32_t pagerToastUntilMs = 0;
	double lastFrameMs = 0.0;
	Clock::time_point startTime = Clock::now();

	uint32_t ElapsedMs() const
	{
		return static_cast<uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - startTime).count());
	}

	void ApplyOverlaySettings()
	{
		androidgame::FlatscreenHudOverrides ov{};
		ov.gameplayHud = overlays.gameplayHud;
		ov.weaponPanel = overlays.weaponPanel;
		ov.clock = overlays.clock;
		ov.areaName = overlays.areaNames;
		ov.vehicleName = overlays.vehicleNames;
		ov.missionTitle = overlays.missionTitle;
		ov.missionPassed = overlays.missionPassed;
		ov.tips = overlays.helpHints;
		ov.radioStation = overlays.radioStationName;
		androidgame::SetFlatscreenHudOverrides(ov);
		gFlatLoading.allowLoadingScreens = overlays.loadingScreens;
		FrontEndMenuManager.m_PrefsShowSubtitles = overlays.subtitles;
#ifdef CUTSCENE_BORDERS_SWITCH
		CMenuManager::m_PrefsCutsceneBorders = overlays.cutsceneBorders;
#endif
		if(!overlays.netPagerAlerts){
			pagerToastText.clear();
			pagerToastUntilMs = 0u;
		}
	}

	void PersistOverlaySettings()
	{
		ApplyOverlaySettings();
		SaveOverlaySettings(overlaySettingsPath, overlays);
	}

	void RestoreNoclipPhysics(CPlayerPed *player)
	{
		if(player != nil){
			player->bUsesCollision = true;
			player->bAffectedByGravity = true;
			player->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			player->SetTurnSpeed(0.0f, 0.0f, 0.0f);
		}
		if(noclipVehPoolRef >= 0){
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				if(CVehicle *v = vPool->GetAt(noclipVehPoolRef)){
					v->bUsesCollision = true;
					v->bAffectedByGravity = true;
					v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
					v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				}
			}
			noclipVehPoolRef = -1;
		}
	}

	void SyncSpectatorToPlayer()
	{
		if(CPlayerPed *p = FindPlayerPed()){
			const CVector pos = p->GetPosition();
			spectatorPos = pos + CVector(0.0f, 0.0f, 4.5f);
			spectatorYaw = lookYaw;
			spectatorPitch = -0.25f;
		}
	}

	void RestoreInvincibleCar()
	{
		if(invincibleVehPoolRef < 0)
			return;
		if(CVehiclePool *vPool = CPools::GetVehiclePool()){
			if(CVehicle *v = vPool->GetAt(invincibleVehPoolRef)){
				v->bCanBeDamaged = true;
				v->bBulletProof = false;
				v->bFireProof = false;
				v->bExplosionProof = false;
				v->bCollisionProof = false;
				v->bMeleeProof = false;
			}
		}
		invincibleVehPoolRef = -1;
	}

	void ApplyFlatCheats(CPlayerPed *player)
	{
		if(player == nil)
			return;
		const bool cheatsPermitted = NetGameSession::AreCheatsAllowed();
		if(!cheatsPermitted){
			if(invulnerableCheat){
				invulnerableCheat = false;
				player->m_bCanBeDamaged = true;
				player->bBulletProof = false;
				player->bFireProof = false;
				player->bExplosionProof = false;
				player->bCollisionProof = false;
				player->bMeleeProof = false;
			}
			if(carInvincibleCheat){
				carInvincibleCheat = false;
				RestoreInvincibleCar();
			}
			return;
		}

		if(invulnerableCheat){
			player->m_bCanBeDamaged = false;
			player->bBulletProof = true;
			player->bFireProof = true;
			player->bExplosionProof = true;
			player->bCollisionProof = true;
			player->bMeleeProof = true;
			if(!player->DyingOrDead() && player->m_fHealth < 100.0f)
				player->m_fHealth = 100.0f;
		}else if(!player->m_bCanBeDamaged){
			player->m_bCanBeDamaged = true;
			player->bBulletProof = false;
			player->bFireProof = false;
			player->bExplosionProof = false;
			player->bCollisionProof = false;
			player->bMeleeProof = false;
		}

		CVehicle *curVeh = (player->bInVehicle && player->m_pMyVehicle != nil) ? player->m_pMyVehicle : nil;
		if(carInvincibleCheat && curVeh != nil){
			const int32 curRef = CPools::GetVehicleRef(curVeh);
			if(invincibleVehPoolRef >= 0 && invincibleVehPoolRef != curRef)
				RestoreInvincibleCar();
			invincibleVehPoolRef = curRef;
			curVeh->bCanBeDamaged = false;
			curVeh->bBulletProof = true;
			curVeh->bFireProof = true;
			curVeh->bExplosionProof = true;
			curVeh->bCollisionProof = true;
			curVeh->bMeleeProof = true;
			if(curVeh->GetStatus() != STATUS_WRECKED){
				curVeh->m_fHealth = 1000.0f;
				if(curVeh->IsCar())
					static_cast<CAutomobile *>(curVeh)->m_fFireBlowUpTimer = 0.0f;
			}
		}else if(invincibleVehPoolRef >= 0){
			RestoreInvincibleCar();
		}
	}

	void ApplyCameraAndControls(double dt, uint32_t nowMs)
	{
		CPlayerPed *player = FindPlayerPed();
		if(player == nil)
			return;

		ApplyFlatCheats(player);

		if(!starterWeaponsGiven && NetGameSession::IsActive() && !NetGameSession::IsStoryCoopActive() &&
		   player->m_rwObject != nil){
			GiveStarterTestWeapons(player);
			starterWeaponsGiven = true;
		}

		const auto &in = Desktop::Input();
		const bool typingInUi = ImGui::GetIO().WantTextInput;
		const bool uiBlocksKeys = in.wantKeyboard || typingInUi;
		auto edgeKey = [&](int key, bool &prev) -> bool {
			const bool cur = in.focused && !uiBlocksKeys && in.keys[key];
			const bool pressed = cur && !prev;
			prev = cur;
			return pressed;
		};
		auto edgeFunctionKey = [&](int key, bool &prev) -> bool {
			// Function keys (F1, F2, F5..F11) work even while the ImGui panel is focused,
			// unless the user is actively typing inside a text input field.
			const bool cur = in.focused && !typingInUi && in.keys[key];
			const bool pressed = cur && !prev;
			prev = cur;
			return pressed;
		};

		// F1 toggles compact connect/telemetry window; F2 toggles Free-Fly Spectator & Entity Inspector.
		if(edgeFunctionKey(Desktop::Key_F1, prevF1))
			showConnectPanel = !showConnectPanel;
		if(edgeFunctionKey(Desktop::Key_F2, prevF2)){
			spectatorMode = !spectatorMode;
			if(spectatorMode)
				SyncSpectatorToPlayer();
		}

		if(edgeKey(Desktop::Key_Tab, prevTab)){
			mouseCaptured = !mouseCaptured;
			Desktop::Settings().capture = mouseCaptured;
			Desktop::SetToolCameraCapture(mouseCaptured);
		}
		if(in.focused && in.keys[Desktop::Key_Escape] && mouseCaptured){
			mouseCaptured = false;
			Desktop::Settings().capture = false;
			Desktop::SetToolCameraCapture(false);
		}

		// Mouse look whenever captured or holding RMB outside ImGui.
		const bool lookActive = in.focused && (mouseCaptured || (!in.wantMouse && in.buttons[1]));
		if(spectatorMode){
			if(lookActive){
				constexpr float kSens = 0.0028f;
				spectatorYaw = flat_math::WrapAngle(spectatorYaw - in.deltaX * kSens);
				spectatorPitch = std::clamp(spectatorPitch - in.deltaY * kSens, -1.48f, 1.48f);
			}
			const bool allowFly = in.focused && !in.wantKeyboard;
			if(allowFly){
				const float fwdIn = (in.keys['W'] ? 1.0f : 0.0f) - (in.keys['S'] ? 1.0f : 0.0f);
				const float rgtIn = (in.keys['D'] ? 1.0f : 0.0f) - (in.keys['A'] ? 1.0f : 0.0f);
				const float upIn = (in.keys['E'] ? 1.0f : 0.0f) - (in.keys['Q'] ? 1.0f : 0.0f);
				const float spd = static_cast<float>(dt) * 26.0f *
					(in.keys[Desktop::Key_Shift] ? 3.5f : 1.0f) *
					(in.keys[Desktop::Key_Control] ? 0.25f : 1.0f);
				const Vec3 fv = flat_math::ForwardFromYawPitch(spectatorYaw, spectatorPitch);
				const Vec3 rv = flat_math::RightFromYaw(spectatorYaw);
				const float mag = std::max(1.0f, std::sqrt(fwdIn * fwdIn + rgtIn * rgtIn + upIn * upIn));
				spectatorPos.x += (spd / mag) * (fwdIn * fv.x + rgtIn * rv.x);
				spectatorPos.y += (spd / mag) * (fwdIn * fv.y + rgtIn * rv.y);
				spectatorPos.z += (spd / mag) * (fwdIn * fv.z + upIn);
				spectatorPos.x = std::clamp(spectatorPos.x, -1950.0f, 1950.0f);
				spectatorPos.y = std::clamp(spectatorPos.y, -1950.0f, 1950.0f);
				spectatorPos.z = std::clamp(spectatorPos.z, -20.0f, 360.0f);
			}
			return;
		}

		if(edgeKey('V', prevKeyV)) firstPersonView = !firstPersonView;
		if(edgeKey('H', prevKeyH)){
			handMode = static_cast<FlatHandMode>((static_cast<int>(handMode) + 1) % 3);
		}
		if(edgeKey('C', prevKeyC)) crouchToggled = !crouchToggled;
		if(edgeKey('P', prevKeyP)) NetGameSession::SendTacticalPingAtAimOrPos();
		if(edgeKey('N', prevKeyN)) noclipFlyMode = !noclipFlyMode;
		if(edgeKey('R', prevKeyR)) NetGameSession::ResetLocalRaceVehicle();
		if(edgeKey('M', prevKeyM)) NetGameSession::CycleVoiceMode(1);
		NetGameSession::SetLocalPushToTalkHeld(in.focused && !in.wantKeyboard && in.keys['T']);

		if(!noclipFlyMode && prevNoclipFlyMode){
			RestoreNoclipPhysics(player);
		}
		prevNoclipFlyMode = noclipFlyMode;

		// Number keys 1..9 quick weapon equip.
		static constexpr eWeaponType kWeaponHotkeys[9] = {
			WEAPONTYPE_UNARMED,
			WEAPONTYPE_BASEBALLBAT,
			WEAPONTYPE_COLT45,
			WEAPONTYPE_UZI,
			WEAPONTYPE_SHOTGUN,
			WEAPONTYPE_AK47,
			WEAPONTYPE_M16,
			WEAPONTYPE_SNIPERRIFLE,
			WEAPONTYPE_ROCKETLAUNCHER
		};
		for(int k = 1; k <= 9; ++k){
			if(edgeKey('0' + k, prevNumKeys[k])){
				if(player->m_rwObject != nil){
					if(!starterWeaponsGiven && !NetGameSession::IsStoryCoopActive()){
						GiveStarterTestWeapons(player);
						starterWeaponsGiven = true;
					}
					player->SetCurrentWeapon(kWeaponHotkeys[k - 1]);
				}
			}
		}

		// F5..F11 quick wanted stars 0..6 (F5=0, F6=1, F7=2, F8=3, F9=4, F10=5, F11=6) for fast police testing.
		for(int f = 0; f < 7; ++f){
			const int sdlKey = Desktop::Key_F5 + f;
			if(edgeFunctionKey(sdlKey, prevFKeys[f])){
				if(player->m_pWanted != nil){
					player->m_pWanted->SetWantedLevel(f);
				}
			}
		}

		if(lookActive){
			constexpr float kSens = 0.0028f;
			lookYaw = flat_math::WrapAngle(lookYaw - in.deltaX * kSens);
			lookPitch = std::clamp(lookPitch - in.deltaY * kSens, -1.20f, 1.20f);
		}

		const uint8_t wbState = CWorld::Players[CWorld::PlayerInFocus].m_WBState;
		if(prevWbState != WBSTATE_PLAYING && wbState == WBSTATE_PLAYING){
			lookYaw = player->m_fRotationCur;
			lookPitch = -0.05f;
		}
		prevWbState = wbState;
		const bool playerCanAct = (wbState == WBSTATE_PLAYING) && !player->DyingOrDead() &&
			(player->m_nPedState != PED_ARRESTED) &&
			(player->m_nPedState != PED_GETUP) &&
			(player->m_nPedState != PED_FALL) &&
			!NetGameSession::IsLocalPassengerTransitioning();

		const bool isPassenger = NetGameSession::IsLocalPlayerPassenger();
		const bool inVehDriver = player->bInVehicle && !isPassenger;

		// Passenger enter/exit with G.
		if(playerCanAct && edgeKey('G', prevKeyG)){
			if(isPassenger){
				NetGameSession::RequestLeavePassengerSeat();
			}else if(!inVehDriver){
				bool rightSide = true, rearHalf = false;
				if(CVehicle *veh = FindNearestVehicleForPlayer(player->GetPosition(), 5.5f, rightSide, rearHalf)){
					// G always requests a passenger seat; on 2-door cars (or front half),
					// force front-right passenger seat 1 so standing near the left side doesn't hijack driver.
					if(!rearHalf)
						rightSide = true;
					NetGameSession::OnExteriorDoorGrabTriggered(veh, rightSide, rearHalf);
				}
			}
		}

		// Driver enter/exit with F (also exits passenger if pressed while passenger).
		if(playerCanAct && edgeKey('F', prevKeyF)){
			if(isPassenger){
				NetGameSession::RequestLeavePassengerSeat();
			}else if(inVehDriver && player->m_pMyVehicle != nil){
				player->SetObjective(OBJECTIVE_LEAVE_CAR, player->m_pMyVehicle);
			}else if(!inVehDriver && !player->EnteringCar()){
				bool rightSide = false, rearHalf = false;
				if(CVehicle *veh = FindNearestVehicleForPlayer(player->GetPosition(), 5.5f, rightSide, rearHalf)){
					player->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, veh);
				}
			}
		}

		const bool allowControls = playerCanAct && in.focused && !in.wantKeyboard;
		const bool aiming = allowControls && !in.wantMouse && in.buttons[1];
		const bool firing = allowControls && !in.wantMouse && in.buttons[0] && (mouseCaptured || aiming);

		if(playerCanAct && noclipFlyMode && !isPassenger){
			CVehicle *flyVeh = (inVehDriver && player->m_pMyVehicle != nil) ? player->m_pMyVehicle : nil;
			CPhysical *target = (flyVeh != nil) ? static_cast<CPhysical *>(flyVeh) : static_cast<CPhysical *>(player);
			if(flyVeh != nil){
				noclipVehPoolRef = CPools::GetVehicleRef(flyVeh);
			}else if(noclipVehPoolRef >= 0){
				if(CVehiclePool *vPool = CPools::GetVehiclePool()){
					if(CVehicle *oldV = vPool->GetAt(noclipVehPoolRef)){
						oldV->bUsesCollision = true;
						oldV->bAffectedByGravity = true;
					}
				}
				noclipVehPoolRef = -1;
			}
			target->bUsesCollision = false;
			target->bAffectedByGravity = false;
			target->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			target->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			if(flyVeh == nil){
				player->bIsInTheAir = false;
				player->bIsLanding = false;
				player->bIsStanding = true;
				player->bWasStanding = true;
				player->m_nMoveState = PEDMOVE_STILL;
			}

			CVector pos = target->GetPosition();
			if(allowControls){
				const float fwdIn = (in.keys['W'] ? 1.0f : 0.0f) - (in.keys['S'] ? 1.0f : 0.0f);
				const float rgtIn = (in.keys['D'] ? 1.0f : 0.0f) - (in.keys['A'] ? 1.0f : 0.0f);
				const float upIn = ((in.keys[Desktop::Key_Space] || in.keys['E']) ? 1.0f : 0.0f) -
					((in.keys[Desktop::Key_Control] || in.keys['Q']) ? 1.0f : 0.0f);
				const float spd = static_cast<float>(dt) * (in.keys[Desktop::Key_Shift] ? 90.0f : 24.0f);
				const Vec3 fv = flat_math::ForwardFromYawPitch(lookYaw, lookPitch);
				const Vec3 rv = flat_math::RightFromYaw(lookYaw);
				const float mag = std::max(1.0f, std::sqrt(fwdIn * fwdIn + rgtIn * rgtIn + upIn * upIn));
				pos.x += (spd / mag) * (fwdIn * fv.x + rgtIn * rv.x);
				pos.y += (spd / mag) * (fwdIn * fv.y + rgtIn * rv.y);
				pos.z += (spd / mag) * (fwdIn * fv.z + upIn);
				pos.x = std::clamp(pos.x, float(WORLD_MIN_X) + 30.0f, float(WORLD_MAX_X) - 30.0f);
				pos.y = std::clamp(pos.y, float(WORLD_MIN_Y) + 30.0f, float(WORLD_MAX_Y) - 30.0f);
				pos.z = std::clamp(pos.z, -20.0f, 420.0f);
			}
			target->SetPosition(pos);
			if(flyVeh == nil){
				player->m_fRotationCur = lookYaw;
				player->m_fRotationDest = lookYaw;
				player->SetHeading(lookYaw);
				if(aiming || firing){
					player->SetAimFlag(lookYaw);
					player->m_fLookDirection = lookYaw;
				}
			}else{
				flyVeh->SetHeading(lookYaw);
			}
			target->GetMatrix().UpdateRW();
			target->UpdateRwFrame();
			target->RemoveAndAdd();

			const eLevelName targetLevel = CTheZones::GetLevelFromPosition(&pos);
			if(targetLevel != LEVEL_GENERIC && targetLevel != CGame::currLevel)
				CGame::currLevel = targetLevel;
		}else if(allowControls && !inVehDriver && !isPassenger && !player->DyingOrDead()){
			float fwdIn = (in.keys['W'] ? 1.0f : 0.0f) - (in.keys['S'] ? 1.0f : 0.0f);
			float rightIn = (in.keys['D'] ? 1.0f : 0.0f) - (in.keys['A'] ? 1.0f : 0.0f);
			const float mag = std::hypot(fwdIn, rightIn);
			if(mag > 0.05f){
				fwdIn /= mag;
				rightIn /= mag;
				const bool sprint = in.keys[Desktop::Key_Shift];
				const float speed = sprint ? 6.4f : (crouchToggled ? 2.2f : 4.2f);
				const Vec3 fVec = flat_math::ForwardFromYawPitch(lookYaw, 0.0f);
				const Vec3 rVec = flat_math::RightFromYaw(lookYaw);
				const float vx = (fVec.x * fwdIn + rVec.x * rightIn) * speed;
				const float vy = (fVec.y * fwdIn + rVec.y * rightIn) * speed;
				CVector curVel = player->GetMoveSpeed();
				player->SetMoveSpeed(vx / 50.0f, vy / 50.0f, curVel.z);
				player->m_nMoveState = sprint ? PEDMOVE_SPRINT : PEDMOVE_RUN;
				const float moveYaw = aiming ? lookYaw : std::atan2(-vx, vy);
				player->m_fRotationCur = moveYaw;
				player->m_fRotationDest = moveYaw;
				player->SetHeading(moveYaw);
			}else if(aiming || firing){
				player->m_fRotationCur = lookYaw;
				player->m_fRotationDest = lookYaw;
				player->SetHeading(lookYaw);
			}
			player->bIsDucking = crouchToggled;
			if(aiming || firing){
				player->SetAimFlag(lookYaw);
				player->m_fLookDirection = lookYaw;
			}
		}else if(allowControls && inVehDriver && player->m_pMyVehicle != nil){
			if(!lookActive){
				const CVector vf = player->m_pMyVehicle->GetForward();
				const float targetYaw = std::atan2(-vf.x, vf.y);
				float diff = flat_math::WrapAngle(targetYaw - lookYaw);
				lookYaw = flat_math::WrapAngle(lookYaw + diff * std::clamp(static_cast<float>(dt) * 4.5f, 0.0f, 1.0f));
			}
		}

		// Weapon firing / melee swinging along exact 3D camera pitch/yaw aim ray.
		const eWeaponType activeWep = player->GetWeapon()->m_eWeaponType;
		if(firing && playerCanAct && activeWep >= WEAPONTYPE_UNARMED){
			const uint32_t cooldownMs =
				(activeWep <= WEAPONTYPE_BASEBALLBAT) ? 420u :
				(activeWep == WEAPONTYPE_UZI || activeWep == WEAPONTYPE_AK47 || activeWep == WEAPONTYPE_M16) ? 110u :
				(activeWep == WEAPONTYPE_SHOTGUN || activeWep == WEAPONTYPE_SNIPERRIFLE) ? 650u : 260u;
			if(nowMs - lastFireMs >= cooldownMs){
				lastFireMs = nowMs;
				const CVector pPos = player->GetPosition();
				const float eyeZ = (player->bInVehicle || isPassenger) ? 0.50f : (crouchToggled ? 0.27f : 0.62f);
				Vec3 origin{}, dir{};
				ComputeFlatAimRay({ pPos.x, pPos.y, pPos.z + eyeZ }, lookYaw, lookPitch, origin, dir);
				const int fireHand = (handMode == FlatHandMode::LeftHand) ? 0 : 1;
				CVector fireStart(origin.x, origin.y, origin.z);
				CVector fireTarget(origin.x + dir.x * 95.0f, origin.y + dir.y * 95.0f, origin.z + dir.z * 95.0f);
				// Bypass own-vehicle collision for drive-by bullets/melee (driver OR passenger),
				// matching singleplayer & VR drive-by rules while still letting close grenades/molotovs damage it.
				CVehicle *ownVeh = (player->bInVehicle && player->m_pMyVehicle != nil) ? player->m_pMyVehicle : nil;
				if(ownVeh == nil)
					NetGameSession::GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
				const bool shieldOwnVeh = (ownVeh != nil) &&
					(activeWep != WEAPONTYPE_GRENADE) && (activeWep != WEAPONTYPE_MOLOTOV);
				bool savedBulletProof = false;
				bool savedCanBeDamaged = true;
				bool removedOwnVeh = false;
				if(shieldOwnVeh){
					savedBulletProof = ownVeh->bBulletProof;
					savedCanBeDamaged = ownVeh->bCanBeDamaged;
					ownVeh->bBulletProof = true;
					ownVeh->bCanBeDamaged = false;
					if(ownVeh->m_entryInfoList.first != nil){
						ownVeh->Remove();
						removedOwnVeh = true;
					}
				}
				player->GetWeapon()->Fire(player, &fireStart);
				if(shieldOwnVeh){
					if(removedOwnVeh)
						ownVeh->Add();
					ownVeh->bBulletProof = savedBulletProof;
					ownVeh->bCanBeDamaged = savedCanBeDamaged;
				}
				NetGameSession::OnLocalWeaponFired(
					fireHand, static_cast<int>(activeWep),
					origin.x, origin.y, origin.z,
					dir.x, dir.y, dir.z);
				if(handMode == FlatHandMode::DualWield){
					NetGameSession::OnLocalWeaponFired(
						0, static_cast<int>(activeWep),
						origin.x, origin.y, origin.z,
						dir.x, dir.y, dir.z);
				}
				(void)fireTarget;
			}
		}

		// Publish simulated 6DoF VR rig pose so VR teammates see our aim/hands/weapons accurately.
		const auto uiSnap = NetGameSession::GetUiSnapshot();
		FlatVrInputState rigIn{};
		rigIn.bodyYawRad = player->m_fRotationCur;
		rigIn.lookYawRad = lookYaw;
		rigIn.lookPitchRad = lookPitch;
		rigIn.crouchFraction = crouchToggled ? 1.0f : 0.0f;
		rigIn.aiming = aiming;
		rigIn.firing = firing;
		rigIn.inVehicle = player->bInVehicle || isPassenger;
		rigIn.vehicleSeat = uiSnap.localVehicleSeat;
		rigIn.activeWeaponType = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(activeWep), 0, 63));
		rigIn.handMode = handMode;
		const FlatSimulatedRigPose simRig = BuildFlatSimulatedRigPose(rigIn);
		NetGameSession::SetLocalSimulatedRigPose(&simRig);
	}

	void DrawUi()
	{
		const auto snap = NetGameSession::GetUiSnapshot();
		CPlayerPed *player = FindPlayerPed();
		const ImGuiIO &io = ImGui::GetIO();
		ImDrawList *ovl = ImGui::GetOverlayDrawList();

		// 3D Floating Entity-Owner & Player Labels when enabled.
		if(overlays.entityOwnerLabels && snap.connected){
			std::vector<NetGameSession::InspectorLabelTarget> labels;
			NetGameSession::GetInspectorTargets(labels);
			Desktop::Picture pic = Desktop::CurrentPicture();
			if(pic.width <= 0 || pic.height <= 0){
				pic.x = 0.0f; pic.y = 0.0f;
				pic.width = io.DisplaySize.x; pic.height = io.DisplaySize.y;
			}
			for(const auto &t : labels){
				ImVec2 scr{};
				if(!ProjectWorldToScreen(activeCam, t.worldPos, pic, scr))
					continue;
				ImU32 fg = IM_COL32(235, 245, 255, 240);
				if(t.kind == 0) fg = t.localOwned ? IM_COL32(95, 255, 130, 255) : IM_COL32(130, 255, 170, 255);
				else if(t.kind == 1) fg = t.localOwned ? IM_COL32(90, 235, 255, 255) : IM_COL32(170, 225, 255, 235);
				else if(t.kind == 3) fg = IM_COL32(115, 165, 255, 255);
				else fg = IM_COL32(255, 205, 105, 225);

				const ImVec2 ts = ImGui::CalcTextSize(t.label.c_str());
				const ImVec2 pMin(scr.x - ts.x * 0.5f - 4.0f, scr.y - ts.y - 4.0f);
				const ImVec2 pMax(scr.x + ts.x * 0.5f + 4.0f, scr.y + 2.0f);
				ovl->AddRectFilled(pMin, pMax, IM_COL32(10, 14, 22, 185), 3.0f);
				ovl->AddText(ImVec2(pMin.x + 4.0f, pMin.y + 2.0f), fg, t.label.c_str());
			}
		}

		// Top spectator / noclip banner.
		if(spectatorMode){
			const char *banner = "FREE-FLY SPECTATOR & ENTITY INSPECTOR (F2 to return to player | WASD+QE fly | Shift fast | RMB/Tab look)";
			const ImVec2 ts = ImGui::CalcTextSize(banner);
			const float cx = io.DisplaySize.x * 0.5f;
			ovl->AddRectFilled(ImVec2(cx - ts.x * 0.5f - 10.0f, 8.0f), ImVec2(cx + ts.x * 0.5f + 10.0f, 30.0f),
				IM_COL32(14, 28, 48, 220), 4.0f);
			ovl->AddText(ImVec2(cx - ts.x * 0.5f, 12.0f), IM_COL32(120, 220, 255, 255), banner);
		}else{
			if(noclipFlyMode){
				const char *banner = "NO-CLIP + FLY ACTIVE (N to toggle | WASD move | Space/E up | Ctrl/Q down | Shift fast)";
				const ImVec2 ts = ImGui::CalcTextSize(banner);
				const float cx = io.DisplaySize.x * 0.5f;
				ovl->AddRectFilled(ImVec2(cx - ts.x * 0.5f - 10.0f, 8.0f), ImVec2(cx + ts.x * 0.5f + 10.0f, 30.0f),
					IM_COL32(42, 24, 12, 220), 4.0f);
				ovl->AddText(ImVec2(cx - ts.x * 0.5f, 12.0f), IM_COL32(255, 210, 110, 255), banner);
			}
			// P1-5: Always-visible lightweight top-center mode HUD strip (visible even when F1 panel is hidden!).
			if(overlays.mpModeAndVoiceHud && snap.connected && !snap.matchSummary.empty() && !lcvr::net::IsFreeRoamMode(snap.selectedMode)){
				char hudStrip[160];
				if(snap.selectedMode == lcvr::net::GameModeId::GtaRace)
					std::snprintf(hudStrip, sizeof(hudStrip), "%s | %s  [R: Reset Car]",
						lcvr::net::GameModeDisplayName(snap.selectedMode), snap.matchSummary.c_str());
				else
					std::snprintf(hudStrip, sizeof(hudStrip), "%s | %s",
						lcvr::net::GameModeDisplayName(snap.selectedMode), snap.matchSummary.c_str());
				const ImVec2 ts = ImGui::CalcTextSize(hudStrip);
				const float cx = io.DisplaySize.x * 0.5f;
				const float yTop = (spectatorMode || noclipFlyMode) ? 36.0f : 8.0f;
				ovl->AddRectFilled(ImVec2(cx - ts.x * 0.5f - 10.0f, yTop),
					ImVec2(cx + ts.x * 0.5f + 10.0f, yTop + 22.0f),
					IM_COL32(14, 18, 28, 210), 4.0f);
				ovl->AddText(ImVec2(cx - ts.x * 0.5f, yTop + 4.0f), IM_COL32(255, 220, 100, 255), hudStrip);
			}
			// P3-8: Lightweight voice / mic status pill at bottom-left when connected with active voice or speakers.
			bool hasVoicePill = false;
			if(overlays.mpModeAndVoiceHud && snap.connected){
				std::string voiceStatus;
				if(snap.localMicTransmitting){
					voiceStatus = std::string("[MIC LIVE: ") + lcvr::net::VoiceChannelModeName(snap.selectedVoice) + "]";
				}else if(snap.selectedVoice != lcvr::net::VoiceChannelMode::Off &&
				         snap.selectedVoiceInputMode == lcvr::net::VoiceInputMode::PushToTalk){
					voiceStatus = "[PTT: HOLD T]";
				}
				for(const auto &pv : snap.peerVoiceStates){
					if(pv.speaking && pv.playerId != snap.localPlayerId){
						if(!voiceStatus.empty()) voiceStatus += "  ";
						voiceStatus += "[TALKING: P" + std::to_string(unsigned(pv.playerId)) + "]";
					}
				}
				if(!voiceStatus.empty()){
					hasVoicePill = true;
					const ImVec2 ts = ImGui::CalcTextSize(voiceStatus.c_str());
					const float yBot = io.DisplaySize.y - 34.0f;
					ovl->AddRectFilled(ImVec2(14.0f, yBot), ImVec2(14.0f + ts.x + 18.0f, yBot + 22.0f),
						IM_COL32(12, 34, 28, 215), 4.0f);
					ovl->AddText(ImVec2(23.0f, yBot + 4.0f), IM_COL32(80, 255, 185, 255), voiceStatus.c_str());
				}
			}
			// Surface VR LovePad/NetGameSession pager notifications (e.g. Pay 'n' Spray, bribes,
			// sandbox/MP alerts) that are not already drawn by GTA III's native CPager HUD.
			if(QuestPagerInbox::Instance().UnreadCount() > 0){
				const auto *newest = QuestPagerInbox::Instance().GetNewestFirst(0);
				QuestPagerInbox::Instance().MarkAllRead();
				if(overlays.netPagerAlerts && newest != nullptr && !newest->text.empty() && !newest->fromNativePager){
					pagerToastText = newest->text;
					pagerToastUntilMs = ElapsedMs() + 3600u;
				}
			}
			if(overlays.netPagerAlerts && !pagerToastText.empty() && ElapsedMs() < pagerToastUntilMs){
				const std::string pill = "[PAGER] " + pagerToastText;
				const ImVec2 ts = ImGui::CalcTextSize(pill.c_str());
				const float yBot = io.DisplaySize.y - (hasVoicePill ? 62.0f : 34.0f);
				ovl->AddRectFilled(ImVec2(14.0f, yBot), ImVec2(14.0f + ts.x + 18.0f, yBot + 22.0f),
					IM_COL32(10, 32, 16, 220), 4.0f);
				ovl->AddText(ImVec2(23.0f, yBot + 4.0f), IM_COL32(115, 255, 130, 255), pill.c_str());
			}
			// Crisp center aim crosshair when aiming or captured (suppressed during cutscenes or
			// when GTA III's native optical sniper/rocket/M16 sight is active).
			const auto &in = Desktop::Input();
			const bool aiming = in.focused && !in.wantMouse && in.buttons[1];
			const bool inCutscene = CCutsceneMgr::IsRunning() || TheCamera.m_WideScreenOn ||
				TheCamera.Cams[TheCamera.ActiveCam].Mode == CCam::MODE_FLYBY;
			const bool onFoot = player != nil && !player->bInVehicle && !NetGameSession::IsLocalPlayerPassenger();
			const eWeaponType heldWep = (player != nil) ? player->GetWeapon()->m_eWeaponType : WEAPONTYPE_UNARMED;
			const bool nativeScopeActive = overlays.weaponScopes && overlays.gameplayHud &&
				onFoot && aiming && !inCutscene &&
				(heldWep == WEAPONTYPE_SNIPERRIFLE ||
				 (firstPersonView && (heldWep == WEAPONTYPE_ROCKETLAUNCHER || heldWep == WEAPONTYPE_M16)));
			if(overlays.aimCrosshair && !inCutscene && !nativeScopeActive && (firstPersonView || aiming || mouseCaptured)){
				const ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
				const ImU32 col = aiming ? IM_COL32(255, 235, 95, 235) : IM_COL32(255, 255, 255, 190);
				ovl->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x - 2, c.y), col, 1.5f);
				ovl->AddLine(ImVec2(c.x + 2, c.y), ImVec2(c.x + 8, c.y), col, 1.5f);
				ovl->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y - 2), col, 1.5f);
				ovl->AddLine(ImVec2(c.x, c.y + 2), ImVec2(c.x, c.y + 8), col, 1.5f);
			}
		}

		if(!showConnectPanel)
			return;

		ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(375, 430), ImGuiCond_FirstUseEver);
		if(ImGui::Begin("LCVR Flatscreen Client (F1 Hide | F2 Spectator)", &showConnectPanel)){
			ImGui::Text("Status: %s | Frame: %.2f ms", snap.statusText.c_str(), lastFrameMs);
			if(snap.connected){
				ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f),
					"CONNECTED | Room: %s | Players: %u/%u | Synced: %zu",
					snap.roomCode.empty() ? "----" : snap.roomCode.c_str(),
					unsigned(snap.activePlayers), unsigned(snap.maxPlayers), snap.syncedEntityCount);
				if(!snap.matchSummary.empty()){
					ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.30f, 1.0f),
						"%s | %s", lcvr::net::GameModeDisplayName(snap.selectedMode), snap.matchSummary.c_str());
				}
			}
			ImGui::Separator();

			if(ImGui::InputText("Player Name", playerNameBuf, sizeof(playerNameBuf))){
				if(SDL_Window *win = static_cast<SDL_Window *>(Desktop::WindowHandle())){
					std::string title = std::string("Liberty City VR — Flatscreen Client (") + playerNameBuf + ")";
					SDL_SetWindowTitle(win, title.c_str());
				}
			}
			ImGui::InputText("Server IP", hostIpBuf, sizeof(hostIpBuf));
			ImGui::InputInt("UDP Port", &port);
			port = std::clamp(port, 1, 65535);
			ImGui::InputText("Password (opt)", joinPasswordBuf, sizeof(joinPasswordBuf));
			ImGui::InputText("Broker IP (WAN)", brokerIpBuf, sizeof(brokerIpBuf));

			if(snap.role == NetGameSession::SessionRole::Offline){
				if(ImGui::Button("Connect (Hard Reload)")){
					NetGameSession::SetLocalPlayerName(playerNameBuf);
					NetGameSession::SetJoinPassword(joinPasswordBuf);
					NetGameSession::SetBrokerEndpoint(brokerIpBuf, static_cast<uint16_t>(brokerPort));
					NetGameSession::RequestJoinWithReload(hostIpBuf, static_cast<uint16_t>(port));
				}
				ImGui::SameLine();
				if(ImGui::Button("Scan LAN")){
					NetGameSession::TriggerLanScan();
				}
				ImGui::SameLine();
				if(ImGui::Button("Save Fav")){
					NetGameSession::SetDirectConnectTarget(hostIpBuf, static_cast<uint16_t>(port));
					NetGameSession::SetJoinPassword(joinPasswordBuf);
					NetGameSession::SetBrokerEndpoint(brokerIpBuf, static_cast<uint16_t>(brokerPort));
					NetGameSession::SetTargetJoinRoomCode(roomCodeBuf);
					NetGameSession::SaveCurrentTargetAsFavorite();
				}
			}else{
				if(ImGui::Button("Disconnect & Reload SP")){
					starterWeaponsGiven = false;
					NetGameSession::RequestDisconnectToSinglePlayerWithReload();
				}
				if(snap.selectedMode == lcvr::net::GameModeId::GtaRace){
					ImGui::SameLine();
					if(ImGui::Button("Reset Race Car (R)"))
						NetGameSession::ResetLocalRaceVehicle();
				}
			}

			ImGui::InputText("Room Code", roomCodeBuf, sizeof(roomCodeBuf));
			ImGui::SameLine();
			if(ImGui::Button("Join Code") && roomCodeBuf[0] != '\0'){
				NetGameSession::SetLocalPlayerName(playerNameBuf);
				NetGameSession::SetJoinPassword(joinPasswordBuf);
				NetGameSession::SetBrokerEndpoint(brokerIpBuf, static_cast<uint16_t>(brokerPort));
				NetGameSession::RequestJoinByRoomCodeWithReload(roomCodeBuf);
			}

			if(!snap.favoriteServers.empty() && snap.role == NetGameSession::SessionRole::Offline){
				ImGui::Separator();
				ImGui::Text("Saved Favorites (%zu):", snap.favoriteServers.size());
				for(size_t fi = 0; fi < snap.favoriteServers.size(); ++fi){
					const auto &fav = snap.favoriteServers[fi];
					char flbl[128];
					std::snprintf(flbl, sizeof(flbl), "Join %s##fav%zu", fav.name.c_str(), fi);
					if(ImGui::SmallButton(flbl)){
						NetGameSession::SetLocalPlayerName(playerNameBuf);
						NetGameSession::SetJoinPassword(fav.password.empty() ? std::string(joinPasswordBuf) : fav.password);
						if(!fav.brokerIp.empty())
							NetGameSession::SetBrokerEndpoint(fav.brokerIp, fav.brokerPort);
						if(!fav.hostIp.empty())
							NetGameSession::RequestJoinWithReload(fav.hostIp, fav.port);
						else
							NetGameSession::RequestJoinByRoomCodeWithReload(fav.roomCode);
					}
					ImGui::SameLine();
					char delLbl[24];
					std::snprintf(delLbl, sizeof(delLbl), "X##delfav%zu", fi);
					if(ImGui::SmallButton(delLbl)){
						NetGameSession::RemoveFavoriteServer(fi);
						break;
					}
				}
			}

			if(!snap.lanServers.empty() && snap.role == NetGameSession::SessionRole::Offline){
				ImGui::Separator();
				ImGui::Text("LAN Servers (%zu):", snap.lanServers.size());
				const EngineVariant localEng = QuestUpstate::Active() ? EngineVariant::Upstate : EngineVariant::Classic;
				const WeaponTableVariant localWep = WeaponTableVariant::StockGta3;
				for(size_t si = 0; si < snap.lanServers.size(); ++si){
					const auto &s = snap.lanServers[si];
					const bool compat = (s.beacon.protocolVersion == kProtocolVersion &&
					                     s.beacon.engine == localEng &&
					                     s.beacon.weapons == localWep);
					const std::string tag = FormatLanServerCompatTag(s.beacon, localEng, localWep);
					char label[160];
					std::snprintf(label, sizeof(label), "Join %s (%s)##lan%zu",
						s.beacon.serverName.c_str(), tag.c_str(), si);
					if(!compat){
						ImGui::TextDisabled("%s (%s)", s.beacon.serverName.c_str(), tag.c_str());
					}else if(ImGui::Button(label)){
						NetGameSession::SetLocalPlayerName(playerNameBuf);
						NetGameSession::RequestJoinWithReload(s.hostIp, s.beacon.gamePort);
					}
				}
			}

			ImGui::Separator();
			ImGui::Checkbox("First-Person View (V) [Off = Stock 3rd-Person]", &firstPersonView);
			if(ImGui::Checkbox("Free-Fly Spectator & Inspector (F2)", &spectatorMode) && spectatorMode)
				SyncSpectatorToPlayer();
			ImGui::Checkbox("No-Clip + Fly (N)", &noclipFlyMode);
			{
				if(!snap.avatarLockedByMode){
					if(ImGui::SmallButton("<##avatar")) NetGameSession::CycleLocalAvatarModel(-1);
					ImGui::SameLine();
					if(ImGui::SmallButton(">##avatar")) NetGameSession::CycleLocalAvatarModel(1);
					ImGui::SameLine();
				}
				ImGui::Text("Avatar: %s%s",
					snap.localAvatarName.empty() ? "CLAUDE (DEFAULT)" : snap.localAvatarName.c_str(),
					snap.avatarLockedByMode ? " [ROLE]" : "");
			}
			if(ImGui::CollapsingHeader("HUD & Overlays")){
				auto drawOverlayToggle = [&](const char *label, bool &field) {
					if(ImGui::Checkbox(label, &field))
						PersistOverlaySettings();
				};
				drawOverlayToggle("HUD & Radar (Health, Money, Wanted, Map)", overlays.gameplayHud);
				drawOverlayToggle("Weapon Icon & Ammo", overlays.weaponPanel);
				drawOverlayToggle("In-Game Clock", overlays.clock);
				drawOverlayToggle("Subtitles (Cutscenes & Missions)", overlays.subtitles);
				drawOverlayToggle("Cutscene Widescreen Borders", overlays.cutsceneBorders);
				drawOverlayToggle("Loading Screens", overlays.loadingScreens);
				drawOverlayToggle("Screen & Splash Fades", overlays.screenFades);
				drawOverlayToggle("Help-Box Hints & Tips", overlays.helpHints);
				drawOverlayToggle("Mission Start Titles", overlays.missionTitle);
				drawOverlayToggle("Mission Passed Banners", overlays.missionPassed);
				drawOverlayToggle("Area / Zone Names", overlays.areaNames);
				drawOverlayToggle("Vehicle Names", overlays.vehicleNames);
				drawOverlayToggle("Radio Station Name", overlays.radioStationName);
				drawOverlayToggle("Weapon Scopes & Reticles", overlays.weaponScopes);
				drawOverlayToggle("Center Aim Crosshair", overlays.aimCrosshair);
				drawOverlayToggle("Net / Sandbox Pager Toasts", overlays.netPagerAlerts);
				drawOverlayToggle("MP Mode Strip & Voice Pill", overlays.mpModeAndVoiceHud);
				drawOverlayToggle("3D Entity-Owner Labels", overlays.entityOwnerLabels);
				if(ImGui::SmallButton("All On##overlays")){
					overlays = OverlaySettings{};
					PersistOverlaySettings();
				}
				ImGui::SameLine();
				if(ImGui::SmallButton("All Off##overlays")){
					overlays = OverlaySettings{
						false, false, false, false, false, false,
						false, false, false, false, false, false,
						false, false, false, false, false, false
					};
					PersistOverlaySettings();
				}
			}
			if(ImGui::CollapsingHeader("Rendering & FX")){
				size_t ctrlCount = 0;
				const auto *ctrls = RendererSettings::Controls(ctrlCount);
				auto findCtrl = [&](const char *name) -> const RendererSettings::Control * {
					for(size_t ci = 0; ci < ctrlCount; ++ci)
						if(std::strcmp(ctrls[ci].name, name) == 0)
							return &ctrls[ci];
					return nullptr;
				};
				auto drawBoolCtrl = [&](const char *label, const char *name) {
					if(const auto *c = findCtrl(name)){
						bool v = c->get() != 0;
						if(ImGui::Checkbox(label, &v)){
							c->set(v ? 1 : 0);
							RendererSettings::ApplySideEffects();
						}
					}
				};
				drawBoolCtrl("Particles & Effects", "RenderParticles");
				drawBoolCtrl("Clouds & Sky", "RenderClouds");
				drawBoolCtrl("3D World Clouds", "WorldSpaceClouds");
				drawBoolCtrl("Coronas & Glow", "RenderCoronas");
				drawBoolCtrl("Weather FX (Rain / Rubbish)", "RenderWeatherFx");
				drawBoolCtrl("World Shadows", "ShadowsEnabled");
				drawBoolCtrl("Distance Fog", "DistanceFog");
				drawBoolCtrl("Modern Water", "ModernWater");
				drawBoolCtrl("Color Filter", "ColorFilter");
				if(const auto *dl = findCtrl("DynamicLights")){
					int mode = dl->get();
					static const char *const kDlNames[] = { "OFF", "ON", "ON + AIR GLOW" };
					const int idx = std::clamp(mode, 0, 2);
					char dlLbl[48];
					std::snprintf(dlLbl, sizeof(dlLbl), "Dynamic Lights: %s", kDlNames[idx]);
					if(ImGui::SmallButton(dlLbl)){
						dl->set((idx + 1) % 3);
						RendererSettings::ApplySideEffects();
					}
				}
			}
			if(snap.connected && lcvr::net::IsTeamGameMode(snap.selectedMode) && !lcvr::net::IsCooperativeMode(snap.selectedMode)){
				const bool cnc = (snap.selectedMode == lcvr::net::GameModeId::CopsAndCrooks);
				ImGui::Text("Team: %s", cnc
					? ((snap.localTeamId % 2u) == 0u ? "CROOKS" : "COPS")
					: ((snap.localTeamId % 2u) == 0u ? "RED" : "BLUE"));
				ImGui::SameLine();
				if(ImGui::Button(cnc ? "Join Crooks" : "Join Red"))
					NetGameSession::RequestSelectTeam(0u);
				ImGui::SameLine();
				if(ImGui::Button(cnc ? "Join Cops" : "Join Blue"))
					NetGameSession::RequestSelectTeam(1u);
				ImGui::SameLine();
				if(ImGui::Button("Auto"))
					NetGameSession::RequestSelectTeam(2u);
			}
			if(snap.connected && snap.selectedMode == lcvr::net::GameModeId::GtaRace){
				if(ImGui::Button("Reset Race Vehicle"))
					NetGameSession::ResetLocalRaceVehicle();
			}
			if(snap.connected && snap.selectedMode == lcvr::net::GameModeId::FreeRoamCoop){
				ImGui::Separator();
				ImGui::Text("Co-op Activities: %s",
					snap.coopActivityState.active ? snap.coopActivitySummary.c_str() : "Idle");
				if(ImGui::SmallButton("Rampage")) NetGameSession::StartCoopActivity(lcvr::net::CoopActivityKind::Rampage);
				ImGui::SameLine();
				if(ImGui::SmallButton("Vigilante")) NetGameSession::StartCoopActivity(lcvr::net::CoopActivityKind::Vigilante);
				ImGui::SameLine();
				if(ImGui::SmallButton("Paramedic")) NetGameSession::StartCoopActivity(lcvr::net::CoopActivityKind::Paramedic);
				if(ImGui::SmallButton("Firefighter")) NetGameSession::StartCoopActivity(lcvr::net::CoopActivityKind::Firefighter);
				ImGui::SameLine();
				if(ImGui::SmallButton("Taxi")) NetGameSession::StartCoopActivity(lcvr::net::CoopActivityKind::Taxi);
				ImGui::SameLine();
				if(ImGui::SmallButton("Stop Activity")) NetGameSession::StopCoopActivity();
			}

			if(snap.role == NetGameSession::SessionRole::Offline){
				ImGui::Separator();
				const bool soloActive = (snap.soloArcadeMode != lcvr::net::SoloArcadeMode::None);
				if(soloActive && !snap.soloArcadeSummary.empty()){
					ImGui::TextColored(ImVec4(0.35f, 0.92f, 1.0f, 1.0f), "Solo Arcade: %s", snap.soloArcadeSummary.c_str());
				}else if(snap.soloArcadeMissionBlocked){
					ImGui::TextDisabled("Solo Arcade: Blocked during story mission");
				}else{
					ImGui::Text("Solo Arcade (Offline SP): Idle");
				}
				if(soloActive){
					if(ImGui::SmallButton("Stop Solo Arcade"))
						NetGameSession::StopSoloArcade();
					if(snap.soloArcadeMode == lcvr::net::SoloArcadeMode::StreetRace){
						ImGui::SameLine();
						if(ImGui::SmallButton("Reset Race Car (R)"))
							NetGameSession::ResetSoloRaceVehicle();
					}
				}
				if(!snap.soloArcadeMissionBlocked){
					if(ImGui::SmallButton("Wave Survival"))
						NetGameSession::StartSoloWaveSurvival(snap.soloWaveArena);
					ImGui::SameLine();
					if(ImGui::SmallButton("<##swarena")) NetGameSession::CycleSoloWaveArena(-1);
					ImGui::SameLine();
					ImGui::Text("%s", lcvr::net::SoloWaveArenaDisplayName(snap.soloWaveArena));
					ImGui::SameLine();
					if(ImGui::SmallButton(">##swarena")) NetGameSession::CycleSoloWaveArena(1);

					if(ImGui::SmallButton("Rampage##solo")) NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Rampage);
					ImGui::SameLine();
					if(ImGui::SmallButton("Vigilante##solo")) NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Vigilante);
					ImGui::SameLine();
					if(ImGui::SmallButton("Paramedic##solo")) NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Paramedic);
					if(ImGui::SmallButton("Firefighter##solo")) NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Firefighter);
					ImGui::SameLine();
					if(ImGui::SmallButton("Taxi##solo")) NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Taxi);

					if(ImGui::SmallButton("Street Race##solo"))
						NetGameSession::StartSoloStreetRace(snap.soloRaceArena, snap.soloRaceVehicleClass, snap.soloRaceLaps);
					ImGui::SameLine();
					if(ImGui::SmallButton("<##srarena")) NetGameSession::CycleSoloRaceArena(-1);
					ImGui::SameLine();
					ImGui::Text("%s", lcvr::net::ArenaDisplayName(snap.soloRaceArena));
					ImGui::SameLine();
					if(ImGui::SmallButton(">##srarena")) NetGameSession::CycleSoloRaceArena(1);

					if(ImGui::SmallButton("<##srveh")) NetGameSession::CycleSoloRaceVehicleClass(-1);
					ImGui::SameLine();
					ImGui::Text("%s (%uL)", lcvr::net::RaceVehicleShortName(snap.soloRaceVehicleClass), unsigned(snap.soloRaceLaps));
					ImGui::SameLine();
					if(ImGui::SmallButton(">##srveh")) NetGameSession::CycleSoloRaceVehicleClass(1);
					ImGui::SameLine();
					if(ImGui::SmallButton("+Lap")) NetGameSession::CycleSoloRaceLaps(1);
				}

				// Singleplayer Sandbox QoL: High-Star Evasion Decay, All-3-Islands Unlock, Quick-Snapshot
				bool spDecay = snap.spHighStarEvasionDecay;
				if(ImGui::Checkbox("2*-6* Police Evasion Decay (SP)", &spDecay))
					NetGameSession::ToggleSinglePlayerHighStarEvasionDecay();
				if(ImGui::SmallButton(snap.spAllIslandsUnlocked ? "All 3 Islands: UNLOCKED" : "All 3 Islands: STORY"))
					NetGameSession::ToggleSinglePlayerAllIslandsUnlocked();
				ImGui::SameLine();
				if(ImGui::SmallButton("Quick-Save Snap"))
					NetGameSession::SaveQuickSnapshot();
				if(snap.quickSnapshotAvailable){
					ImGui::SameLine();
					char qLbl[64];
					std::snprintf(qLbl, sizeof(qLbl), "Restore (%s)", snap.quickSnapshotLabel.c_str());
					if(ImGui::SmallButton(qLbl))
						NetGameSession::RequestRestoreQuickSnapshot();
				}
				if(ImGui::SmallButton("3D Ping (P)"))
					NetGameSession::SendTacticalPingAtAimOrPos();
				if(snap.spPingActive){
					ImGui::SameLine();
					char pLbl[48];
					std::snprintf(pLbl, sizeof(pLbl), "Clear Ping (%dm)", int(std::round(snap.spPingDistanceM)));
					if(ImGui::SmallButton(pLbl))
						NetGameSession::ClearLocalTacticalPing();
				}
				ImGui::SameLine();
				if(ImGui::SmallButton("Unflip Car (R)"))
					NetGameSession::UnflipOrResetLocalVehicle();
				bool spAutoUnflip = snap.spAutoUnflipCar;
				if(ImGui::Checkbox("Auto-Unflip Overturned Car (3s)", &spAutoUnflip))
					NetGameSession::ToggleSinglePlayerAutoUnflipCar();
				bool comfortCurb = snap.comfortCurbDragRecovery;
				if(ImGui::Checkbox("Curb Eject / Drag Recovery (Horizon-Lock)", &comfortCurb))
					NetGameSession::ToggleComfortCurbDragRecovery();
			}

			ImGui::Separator();
			const bool cheatsPermitted = NetGameSession::AreCheatsAllowed();
			if(cheatsPermitted){
				if(ImGui::Button(invulnerableCheat ? "Invulnerable: ON" : "Invulnerable: OFF"))
					invulnerableCheat = !invulnerableCheat;
				ImGui::SameLine();
				if(ImGui::Button("Add Weapons") && player != nil && player->m_rwObject != nil){
					GiveStarterTestWeapons(player);
					starterWeaponsGiven = true;
				}
				ImGui::SameLine();
				if(ImGui::Button(carInvincibleCheat ? "Undamageable Car: ON" : "Undamageable Car: OFF")){
					carInvincibleCheat = !carInvincibleCheat;
					if(!carInvincibleCheat)
						RestoreInvincibleCar();
				}
			}else{
				ImGui::TextDisabled("Cheats disabled by server");
			}
			ImGui::Text("VR Sim Hand (H): %s | Mouse (Tab): %s",
				FlatHandModeName(handMode), mouseCaptured ? "CAPTURED" : "FREE");
			if(player != nil){
				const CVector p = player->GetPosition();
				const int stars = (player->m_pWanted != nil) ? player->m_pWanted->GetWantedLevel() : 0;
				ImGui::Text("Pos: (%.1f, %.1f, %.1f) | HP: %.0f | Stars: %d | Seat: %u",
					p.x, p.y, p.z, player->m_fHealth, stars, unsigned(snap.localVehicleSeat));
			}
			ImGui::TextWrapped("Controls: WASD move, Shift sprint/boost, C crouch, N noclip+fly (Space/E up, Ctrl/Q down), RMB aim/pitch, LMB fire, 1-9 weapons, F driver, G passenger, P 3D ping, M voice mode, T push-to-talk, R reset race car, V 3rd/1st cam, F1 panel, F2 spectator, F5-F11 stars (0-6).");

			if(snap.connected){
				ImGui::Separator();
				ImGui::Text("Voice: %s | Input: %s | Vol: %u%%%s",
					lcvr::net::VoiceChannelModeName(snap.selectedVoice),
					lcvr::net::VoiceInputModeName(snap.selectedVoiceInputMode),
					unsigned(snap.masterVoiceVolumePct),
					snap.localMicTransmitting ? " [LIVE]" : "");
				if(ImGui::SmallButton("Voice Mode (M)")) NetGameSession::CycleVoiceMode(1);
				ImGui::SameLine();
				if(ImGui::SmallButton("VAD / PTT")) NetGameSession::CycleVoiceInputMode(1);
				ImGui::SameLine();
				if(ImGui::SmallButton("Vol-")) NetGameSession::CycleMasterVoiceVolume(-1);
				ImGui::SameLine();
				if(ImGui::SmallButton("Vol+")) NetGameSession::CycleMasterVoiceVolume(1);
				ImGui::SameLine();
				if(ImGui::SmallButton(snap.showPlayerNameplates ? "Tags: ON" : "Tags: OFF"))
					NetGameSession::CycleShowPlayerNameplates(1);
			}

			if(!snap.scoreboard.empty()){
				ImGui::Separator();
				ImGui::Text("Scoreboard:");
				const bool showTeams = lcvr::net::IsTeamGameMode(snap.selectedMode) &&
					!lcvr::net::IsCooperativeMode(snap.selectedMode);
				for(const auto &r : snap.scoreboard){
					bool speaking = false, muted = false;
					uint8_t volPct = 100u;
					for(const auto &pv : snap.peerVoiceStates){
						if(pv.playerId == r.playerId){
							speaking = pv.speaking; muted = pv.muted; volPct = pv.volumePct; break;
						}
					}
					const char *tag = !showTeams ? "" :
						(snap.selectedMode == lcvr::net::GameModeId::CopsAndCrooks
							? ((r.teamId % 2u) == 0u ? "[CRK] " : "[COP] ")
							: ((r.teamId % 2u) == 0u ? "[RED] " : "[BLU] "));
					ImGui::Text("  %s%sP%u %-14s K:%u D:%u S:%u",
						speaking ? "[TALK] " : "",
						tag, unsigned(r.playerId), r.name.c_str(),
						unsigned(r.kills), unsigned(r.deaths), unsigned(r.score));
					if(r.playerId != snap.localPlayerId){
						ImGui::SameLine();
						char btnId[32];
						if(muted) std::snprintf(btnId, sizeof(btnId), "UNMUTE##v%u", unsigned(r.playerId));
						else std::snprintf(btnId, sizeof(btnId), "%u%%##v%u", unsigned(volPct), unsigned(r.playerId));
						if(ImGui::SmallButton(btnId))
							NetGameSession::CyclePeerVoiceVolume(r.playerId, 1);
					}
				}
			}
		}
		ImGui::End();
	}
};

static FlatClientState *gFlatClient = nullptr;
static void DrawFlatClientUiCallback()
{
	if(gFlatClient) gFlatClient->DrawUi();
}

} // namespace

int Run(const StartupOptions &opts)
{
	FlatClientState st{};
	st.opts = opts;
	st.overlaySettingsPath = OverlaySettingsPath(opts.userDir);
	LoadOverlaySettings(st.overlaySettingsPath, st.overlays);
	std::snprintf(st.hostIpBuf, sizeof(st.hostIpBuf), "%s", opts.connectIp.c_str());
	st.port = static_cast<int>(opts.connectPort);
	std::snprintf(st.playerNameBuf, sizeof(st.playerNameBuf), "%s", opts.playerName.c_str());
	st.firstPersonView = opts.startFirstPerson;
	st.spectatorMode = opts.startSpectator;
	st.startTime = Clock::now();
	gFlatClient = &st;

	RenderDebug::Settings renderSettings{};
	renderSettings.width = 1280;
	renderSettings.height = 720;
	renderSettings.views = 1;
	renderSettings.windowWidth = 1280;
	renderSettings.windowHeight = 760;
	renderSettings.vsync = true;

	RenderDebug::Vulkan gpu;
	FlatRenderTarget target;
	bool engineInitialized = false;
	bool gameInitialized = false;

	try {
		androidgame::SetNonVrFlatscreenMode(true);

		auto &o = Desktop::Settings();
		o.panel = false; // We manage F1 ourselves so stock Desktop panel never obscures HUD
		o.statistics = false;
		o.capture = false;
		o.fitSource = true;
		o.vsync = true;
		o.eye = 0;
		o.sideBySide = false;

		SDL_Window *win = static_cast<SDL_Window *>(Desktop::WindowHandle());
		SDL_SetWindowResizable(win, true);
		SDL_SetWindowSize(win, renderSettings.windowWidth, renderSettings.windowHeight);
		const std::string title = "Liberty City VR — Flatscreen Client (" + opts.playerName + ")";
		SDL_SetWindowTitle(win, title.c_str());

		gpu.Open(renderSettings);
		const auto &a = gpu.context;
		RenderDebug::sessionGraphics = {};
		RenderDebug::sessionGraphics.instance = a.instance;
		RenderDebug::sessionGraphics.physicalDevice = a.physicalDevice;
		RenderDebug::sessionGraphics.device = a.device;
		RenderDebug::sessionGraphics.fragmentStoresAndAtomicsEnabled = a.fragmentStoresAndAtomicsEnabled;
		RenderDebug::sessionGraphics.fragmentDensityMapEnabled = a.fragmentDensityMapEnabled;
		RenderDebug::sessionGraphics.enabledFeatures = a.enabledFeatures;
		RenderDebug::sessionGraphics.maxSamplerAnisotropy = a.maxSamplerAnisotropy;
		RenderDebug::sessionGraphics.queue = a.queue;
		RenderDebug::sessionGraphics.queueFamilyIndex = a.queueFamilyIndex;
		RenderDebug::sessionGraphics.width = a.width;
		RenderDebug::sessionGraphics.height = a.height;
		RenderDebug::sessionGraphics.renderScaleEffectivePercent = a.renderScaleEffectivePercent;
		RenderDebug::sessionGraphics.viewCount = a.viewCount;
		RenderDebug::sessionGraphics.colourFormat = a.colourFormat;

		RenderDebug::Check(target.Create(a), "Create flat client render target");
		RenderDebug::Check(androidgame::Initialise(a), "Initialize shared renderer");
		engineInitialized = true;

		gFlatLoading.target = &target;
		gFlatLoading.inMainFrame = false;
		gFlatLoading.inLoadingFrame = false;
		st.ApplyOverlaySettings();
		androidgame::SetFlatscreenLoadingFrameCallbacks(&BeginFlatLoadingFrame, &PresentFlatLoadingFrame);

		// Present initial loading splash immediately while game services and world data initialize.
		if(st.overlays.loadingScreens)
			LoadingScreen(nil, nil, "loadsc0");

		// Boot standard GTA III singleplayer world first so main.scm allocates Players[0].m_pPed.
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		RenderDebug::Check(CGame::InitialiseOnceAfterRW(), "Initialize game services");
		Desktop::InitializeGameInput();
		RenderDebug::Check(CGame::Initialise("DATA\\GTA3.DAT"), "Initialize GTA III game world");
		gameInitialized = true;
		// Re-apply saved flatscreen overlay preferences after re3.ini loading.
		st.ApplyOverlaySettings();

		FrontEndMenuManager.m_bGameNotLoaded = false;
		FrontEndMenuManager.m_bMenuActive = false;
		CGame::playingIntro = false;
		if(!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing())
			TheCamera.m_WideScreenOn = false;
		gGameState = GS_PLAYING_GAME;
		CTimer::Initialise();
		DMAudio.ChangeMusicMode(MUSICMODE_GAME);

		// Ensure Players[0].m_pPed is constructed cleanly.
		for(int i = 0; i < 4 && FindPlayerPed() == nil; ++i)
			CTheScripts::Process();
		if(CPlayerPed *p = FindPlayerPed()){
			st.lookYaw = p->m_fRotationCur;
			st.SyncSpectatorToPlayer();
		}

		NetGameSession::SetLocalPlayerName(opts.playerName);
		if(opts.verifyRaceRoads){
			using namespace lcvr::net;
			// Verify Salvatore Leone special character ("frankie") is present in gta3.img extra objects dir.
			if(CStreaming::ms_pExtraObjectsDir != nil){
				uint32 pos = 0, sz = 0;
				const bool hasFrankie = CStreaming::ms_pExtraObjectsDir->FindItem("frankie", pos, sz);
				if(hasFrankie){
					CStreaming::RequestSpecialChar(0, "frankie", STREAMFLAGS_DONT_REMOVE);
					CStreaming::LoadAllRequestedModels(false);
				}
				std::fprintf(stderr, "[BossModel] frankie in extraObjectsDir=%d loaded=%d\n",
					hasFrankie ? 1 : 0, CStreaming::HasSpecialCharLoaded(0) ? 1 : 0);
			}
			auto findBestSurfaceCarNode = [&](float tx, float ty, float minZ, float maxR) -> int32 {
				int32 best = -1;
				float bestD2 = maxR * maxR;
				for(int gx = -3; gx <= 3; ++gx){
					for(int gy = -3; gy <= 3; ++gy){
						const float sx = tx + float(gx) * 30.0f;
						const float sy = ty + float(gy) * 30.0f;
						const int32 idx = ThePaths.FindNodeClosestToCoors(CVector(sx, sy, 24.0f), PATH_CAR, 55.0f, false, false);
						if(idx < 0 || idx >= ThePaths.m_numPathNodes)
							continue;
						const CVector p = ThePaths.m_pathNodes[idx].GetPosition();
						if(p.z < minZ)
							continue;
						const float dx = p.x - tx;
						const float dy = p.y - ty;
						const float d2 = dx * dx + dy * dy;
						if(d2 >= bestD2)
							continue;
						bool fLow = false, fSky = false;
						const float zLow = CWorld::FindGroundZFor3DCoord(p.x, p.y, p.z + 2.5f, &fLow);
						const float zSky = CWorld::FindGroundZFor3DCoord(p.x, p.y, p.z + 35.0f, &fSky);
						if(!fLow || std::fabs(zLow - p.z) > 3.0f)
							continue;
						if(fSky && zSky > zLow + 2.5f)
							continue;
						bestD2 = d2;
						best = idx;
					}
				}
				return best;
			};
			auto auditPoint = [&](const char *tag, const Vec3 &pt) {
				CVector probe(pt.x, pt.y, pt.z);
				CStreaming::LoadScene(probe);
				const int32 node = ThePaths.FindNodeClosestToCoors(probe, PATH_CAR, 90.0f, false, false);
				bool fLow = false, fSky = false;
				const float zLow = CWorld::FindGroundZFor3DCoord(pt.x, pt.y, pt.z + 2.5f, &fLow);
				const float zSky = CWorld::FindGroundZFor3DCoord(pt.x, pt.y, pt.z + 35.0f, &fSky);
				const bool roofAbove = fLow && fSky && (zSky > zLow + 2.5f);
				if(node >= 0 && node < ThePaths.m_numPathNodes){
					const CVector rp = ThePaths.m_pathNodes[node].GetPosition();
					const float dist = std::hypot(rp.x - pt.x, rp.y - pt.y);
					std::fprintf(stderr, "  %s: cfg=(%.1f, %.1f, %.1f) -> road=(%.1f, %.1f, %.1f) d=%.1fm zLow=%.1f zSky=%.1f%s\n",
						tag, pt.x, pt.y, pt.z, rp.x, rp.y, rp.z, dist,
						fLow ? zLow : -999.0f, fSky ? zSky : -999.0f,
						roofAbove ? " [ROOF_OVERHEAD!]" : "");
					if(dist > 2.0f || roofAbove || !fLow || pt.z < 8.0f){
						const int32 surf = findBestSurfaceCarNode(pt.x, pt.y, 9.0f, 140.0f);
						if(surf >= 0){
							const CVector sp = ThePaths.m_pathNodes[surf].GetPosition();
							std::fprintf(stderr, "    -> BEST_OPEN_SURFACE: (%.1f, %.1f, %.1f)\n", sp.x, sp.y, sp.z);
						}
					}
				}else{
					std::fprintf(stderr, "  %s: cfg=(%.1f, %.1f, %.1f) -> NO_ROAD_NODE\n",
						tag, pt.x, pt.y, pt.z);
				}
			};
			auto auditSegment = [&](uint8_t aIdx, const Vec3 &a, uint8_t bIdx, const Vec3 &b) {
				CPathNode *nodes[64]{};
				int16 numNodes = 0;
				float roadDist = -1.0f;
				ThePaths.DoPathSearch(PATH_CAR, CVector(a.x, a.y, a.z), -1, CVector(b.x, b.y, b.z),
					nodes, &numNodes, 64, nil, &roadDist, 3000.0f, -1);
				const float euclid = std::hypot(b.x - a.x, b.y - a.y);
				const float ratio = (euclid > 1.0f && roadDist > 0.0f) ? (roadDist / euclid) : 99.0f;
				if(numNodes <= 0 || ratio > 1.55f){
					std::fprintf(stderr, "  SEG %u->%u: euclid=%.0fm road=%.0fm ratio=%.2f nodes=%d [DETOUR_WARN!]\n",
						unsigned(aIdx), unsigned(bIdx), euclid, roadDist, ratio, int(numNodes));
					if(numNodes >= 3){
						const CVector mid = nodes[numNodes / 2]->GetPosition();
						std::fprintf(stderr, "    -> PATH_MID: (%.1f, %.1f, %.1f)\n", mid.x, mid.y, mid.z);
					}
				}else{
					std::fprintf(stderr, "  SEG %u->%u: euclid=%.0fm road=%.0fm ratio=%.2f nodes=%d OK\n",
						unsigned(aIdx), unsigned(bIdx), euclid, roadDist, ratio, int(numNodes));
				}
			};
			for(uint8_t aid = 0; aid <= static_cast<uint8_t>(kMaxArenaMapId); ++aid){
				const ArenaMapId arena = static_cast<ArenaMapId>(aid);
				if(arena == ArenaMapId::RedLight || arena == ArenaMapId::TheSewer)
					continue;
				ObjectiveModeController oc;
				oc.Reset(GameModeId::GtaRace, arena);
				const auto &s = oc.State();
				std::fprintf(stderr, "[RaceAudit] Arena %u (%s) cps=%u:\n",
					unsigned(aid), ArenaDisplayName(arena), unsigned(s.checkpointCount));
				for(uint8_t i = 0; i < s.checkpointCount; ++i){
					char tag[16];
					std::snprintf(tag, sizeof(tag), "CP%u", unsigned(i));
					auditPoint(tag, s.checkpoints[i]);
				}
				for(uint8_t i = 0; i < s.checkpointCount; ++i){
					const uint8_t j = static_cast<uint8_t>((i + 1u) % s.checkpointCount);
					auditSegment(i, s.checkpoints[i], j, s.checkpoints[j]);
				}
				std::fprintf(stderr, "[CnCAudit] Arena %u (%s):\n", unsigned(aid), ArenaDisplayName(arena));
				for(uint16_t r = 1u; r <= 4u; ++r){
					oc.Reset(GameModeId::CopsAndCrooks, arena, r, 6u, false);
					const auto &cs = oc.State();
					const float dAB = std::hypot(cs.getawayPos.x - cs.crooksSpawnPos.x, cs.getawayPos.y - cs.crooksSpawnPos.y);
					const float dCA = std::hypot(cs.copsSpawnPos.x - cs.crooksSpawnPos.x, cs.copsSpawnPos.y - cs.crooksSpawnPos.y);
					const float dCB = std::hypot(cs.copsSpawnPos.x - cs.getawayPos.x, cs.copsSpawnPos.y - cs.getawayPos.y);
					std::fprintf(stderr, "  R%u: d(A,B)=%.0fm d(Cops,A)=%.0fm d(Cops,B)=%.0fm\n",
						unsigned(r), dAB, dCA, dCB);
					auditPoint("  CrooksA", cs.crooksSpawnPos);
					auditPoint("  CopsMid", cs.copsSpawnPos);
					auditPoint("  GetawayB", cs.getawayPos);
				}
			}
			CGame::ShutDown();
			androidgame::Shutdown();
			target.Destroy();
			Desktop::ShutdownGpu();
			gpu.Close();
			gFlatClient = nullptr;
			return 0;
		}
		NetGameSession::TriggerLanScan();
		if(opts.autoConnect){
			NetGameSession::RequestJoinWithReload(opts.connectIp, opts.connectPort);
		}

		Desktop::SetToolUi(DrawFlatClientUiCallback);
		Desktop::SetToolFunctionKeyPassthrough(true);

		auto prevClock = Clock::now();
		unsigned rendered = 0;
		const uint32_t minRunMs = opts.minSeconds > 0.0 ? static_cast<uint32_t>(opts.minSeconds * 1000.0) : 0u;
		auto shouldContinue = [&]() -> bool {
			if(platform::exitRequested() || Desktop::QuitRequested())
				return false;
			if(opts.frameLimit == 0 && minRunMs == 0u)
				return true;
			const bool framesDone = (opts.frameLimit == 0) || (rendered >= opts.frameLimit);
			const bool timeDone = (minRunMs == 0u) || (st.ElapsedMs() >= minRunMs);
			return !(framesDone && timeDone);
		};

		bool everConnected = false;
		size_t maxSyncedEntities = 0;
		while(shouldContinue()){
			const auto frameStart = Clock::now();
			const double dt = std::clamp(
				std::chrono::duration<double>(frameStart - prevClock).count(), 0.001, 0.05);
			prevClock = frameStart;

			Desktop::Pump();
			NetGameSession::PollBackgroundNetwork();

			// Top-of-frame hard SP <-> MP world reload (exact same boundary as VR android.cpp).
			if(NetGameSession::HasPendingWorldTransition()){
				st.starterWeaponsGiven = false;
				st.noclipFlyMode = false;
				st.prevNoclipFlyMode = false;
				st.noclipVehPoolRef = -1;
				st.invincibleVehPoolRef = -1;
				if(st.overlays.loadingScreens)
					LoadingScreen("Switching World", nil, "loadsc0");
				NetGameSession::ExecutePendingWorldTransition();
				st.ApplyOverlaySettings();
				if(CPlayerPed *p = FindPlayerPed()){
					st.lookYaw = p->m_fRotationCur;
					if(st.spectatorMode) st.SyncSpectatorToPlayer();
				}
				continue;
			}

			Desktop::BeginUi();

			// Suppress stock pause/settings menu so flatscreen test client never pauses MP!
			FrontEndMenuManager.m_bMenuActive = false;
			CTimer::m_UserPause = false;
			CTimer::m_CodePause = false;
			CTimer::Update();
			RenderDebug::sessionTime = static_cast<long long>(st.ElapsedMs()) * 1000000LL;

			Desktop::UpdateGameInput();
			st.ApplyCameraAndControls(dt, st.ElapsedMs());

			// Step full native re3 simulation + VrScripting::OnGameTick() -> NetGameSession::Tick()!
			CPointLights::InitPerFrame();
			CGame::Process();

			// Keep No-Clip + Fly velocity/gravity pinned after CGame::Process() so native physics
			// never pulls the flying player/car downward between frames.
			if(st.noclipFlyMode && !st.spectatorMode){
				if(CPlayerPed *lp = FindPlayerPed(); lp != nil && !lp->DyingOrDead() && !NetGameSession::IsLocalPlayerPassenger()){
					CPhysical *t = (lp->bInVehicle && lp->m_pMyVehicle != nil)
						? static_cast<CPhysical *>(lp->m_pMyVehicle)
						: static_cast<CPhysical *>(lp);
					t->bUsesCollision = false;
					t->bAffectedByGravity = false;
					t->SetMoveSpeed(0.0f, 0.0f, 0.0f);
					t->SetTurnSpeed(0.0f, 0.0f, 0.0f);
					lp->m_pCurSurface = nil;
					lp->m_pCurrentPhysSurface = nil;
					if(lp->bInVehicle && lp->m_pMyVehicle != nil)
						lp->m_pMyVehicle->m_pCurGroundEntity = nil;
				}
			}

			// Pump real GTA III audio every frame (engines, sirens, gunfire, speech, radio)!
			DMAudio.Service();

			if(NetGameSession::IsLocalPlayerPassenger()){
				NetGameSession::SyncLocalPassengerSeatPose(true);
			}

			const auto snap = NetGameSession::GetUiSnapshot();
			if(snap.connected){
				everConnected = true;
				maxSyncedEntities = std::max(maxSyncedEntities, snap.syncedEntityCount);
			}

			// Compute monoscopic render camera (F2 Free-Fly Spectator, Stock 3rd-Person, or 1st-Person).
			CPlayerPed *player = FindPlayerPed();
			bool prevPlayerVis = true;
			bool hidPlayer = false;
			st.activeCam.width = renderSettings.width;
			st.activeCam.height = renderSettings.height;

			float scPos[3]{}, scFwd[3]{}, scUp[3]{};
			float scFov = 70.0f;
			const bool coopScriptedCam = !st.spectatorMode && !CCutsceneMgr::IsRunning() &&
				NetGameSession::GetActiveCoopScriptedCamera(scPos, scFwd, scUp, scFov);
			const bool flatCutsceneCam = !st.spectatorMode &&
				(coopScriptedCam || CCutsceneMgr::IsRunning() || TheCamera.m_WideScreenOn ||
				 TheCamera.Cams[TheCamera.ActiveCam].Mode == CCam::MODE_FLYBY);

			if(st.spectatorMode){
				const Vec3 fwdV = flat_math::ForwardFromYawPitch(st.spectatorYaw, st.spectatorPitch);
				const CVector forward(fwdV.x, fwdV.y, fwdV.z);
				CVector right = CrossProduct(forward, CVector(0.0f, 0.0f, 1.0f));
				if(right.MagnitudeSqr() > 1e-6f) right.Normalise();
				else right = CVector(1.0f, 0.0f, 0.0f);
				CVector up = CrossProduct(right, forward);
				up.Normalise();
				st.activeCam.pos = st.spectatorPos;
				st.activeCam.right = right;
				st.activeCam.forward = forward;
				st.activeCam.up = up;
				st.activeCam.fovDeg = 78.0f;
			}else if(coopScriptedCam){
				CVector fwd(scFwd[0], scFwd[1], scFwd[2]);
				if(fwd.MagnitudeSqr() > 1e-6f) fwd.Normalise();
				else fwd = CVector(0.0f, 1.0f, 0.0f);
				CVector up(scUp[0], scUp[1], scUp[2]);
				if(up.MagnitudeSqr() > 1e-6f) up.Normalise();
				else up = CVector(0.0f, 0.0f, 1.0f);
				CVector right = CrossProduct(fwd, up);
				if(right.MagnitudeSqr() > 1e-6f) right.Normalise();
				else right = CVector(1.0f, 0.0f, 0.0f);
				up = CrossProduct(right, fwd);
				up.Normalise();
				st.activeCam.pos = CVector(scPos[0], scPos[1], scPos[2]);
				st.activeCam.forward = fwd;
				st.activeCam.up = up;
				st.activeCam.right = right;
				st.activeCam.fovDeg = std::clamp(scFov, 20.0f, 120.0f);
			}else if(flatCutsceneCam){
				st.activeCam.pos = TheCamera.GetPosition();
				st.activeCam.forward = TheCamera.GetForward();
				st.activeCam.up = TheCamera.GetUp();
				st.activeCam.right = -TheCamera.GetRight();
				const float camFov = TheCamera.Cams[TheCamera.ActiveCam].FOV;
				st.activeCam.fovDeg = (camFov >= 20.0f && camFov <= 120.0f) ? camFov : 70.0f;
			}else if(player != nil){
				const CVector pPos = player->GetPosition();
				const bool seated = player->bInVehicle || NetGameSession::IsLocalPlayerPassenger();
				const float eyeZ = seated ? 0.55f : (st.crouchToggled ? 0.27f : 0.65f);
				const Vec3 fwdV = flat_math::ForwardFromYawPitch(st.lookYaw, st.lookPitch);
				const CVector forward(fwdV.x, fwdV.y, fwdV.z);
				CVector right = CrossProduct(forward, CVector(0.0f, 0.0f, 1.0f));
				if(right.MagnitudeSqr() > 1e-6f) right.Normalise();
				else right = CVector(1.0f, 0.0f, 0.0f);
				CVector up = CrossProduct(right, forward);
				up.Normalise();

				const auto &in = Desktop::Input();
				const bool aiming = in.focused && !in.wantMouse && in.buttons[1];
				const eWeaponType heldWep = player->GetWeapon()->m_eWeaponType;
				const bool sniperScoped = st.overlays.weaponScopes && st.overlays.gameplayHud &&
					!seated && aiming && heldWep == WEAPONTYPE_SNIPERRIFLE;
				const CVector pivot = pPos + CVector(0.0f, 0.0f, eyeZ);
				CVector camPos = pivot;
				if(st.firstPersonView || sniperScoped){
					prevPlayerVis = player->bIsVisible;
					player->bIsVisible = false;
					hidPlayer = true;
					st.activeCam.fovDeg = sniperScoped ? 22.0f : (aiming ? 64.0f : 80.0f);
				}else{
					const float dist = seated ? 5.8f : (aiming ? 2.15f : 3.75f);
					const float shoulderRight = seated ? 0.0f : (aiming ? 0.48f : 0.18f);
					const float liftZ = seated ? 1.55f : (aiming ? 0.22f : 0.55f);
					CVector desired = pivot - forward * dist + right * shoulderRight + CVector(0.0f, 0.0f, liftZ);
					// Pull camera forward if a building/wall sits between Claude and desired camera position.
					CColPoint colPt{};
					CEntity *hitEnt = nil;
					if(CWorld::ProcessLineOfSight(pivot, desired, colPt, hitEnt, true, false, false, true, false, false, true)){
						const CVector d = colPt.point - pivot;
						const float len = d.Magnitude();
						if(len > 0.35f)
							desired = pivot + d * ((len - 0.25f) / len);
					}
					camPos = desired;
					st.activeCam.fovDeg = aiming ? 58.0f : 70.0f;
				}
				st.activeCam.pos = camPos;
				st.activeCam.right = right;
				st.activeCam.forward = forward;
				st.activeCam.up = up;
			}

			int16 flatScopeCamMode = CCam::MODE_NONE;
			if(st.overlays.weaponScopes && st.overlays.gameplayHud &&
			   !st.spectatorMode && !flatCutsceneCam && player != nil &&
			   !player->bInVehicle && !NetGameSession::IsLocalPlayerPassenger()){
				const auto &in = Desktop::Input();
				const bool aiming = in.focused && !in.wantMouse && in.buttons[1];
				const eWeaponType heldWep = player->GetWeapon()->m_eWeaponType;
				if(aiming && heldWep == WEAPONTYPE_SNIPERRIFLE)
					flatScopeCamMode = CCam::MODE_SNIPER;
				else if(aiming && st.firstPersonView && heldWep == WEAPONTYPE_ROCKETLAUNCHER)
					flatScopeCamMode = CCam::MODE_ROCKETLAUNCHER;
				else if(aiming && st.firstPersonView && heldWep == WEAPONTYPE_M16)
					flatScopeCamMode = CCam::MODE_M16_1STPERSON;
			}

			if(flatCutsceneCam){
				// Keep TheCamera's native cutscene spline matrix intact and sync Scene.camera + Vulkan projection.
				const float fovDeg = st.activeCam.fovDeg;
				const float nearClip = 0.12f;
				const float farClip = 1500.0f;
				CDraw::SetFOV(fovDeg);
				CDraw::SetAspectRatio(float(st.activeCam.width) / float(std::max(1, st.activeCam.height)));
				const float viewWindowX = float(std::tan(double(fovDeg) * 3.141592653589793 / 360.0));
				const float viewWindowY = float(double(viewWindowX) * double(st.activeCam.height) / double(std::max(1, st.activeCam.width)));
				if(Scene.camera != nil){
					RwFrame *frame = RwCameraGetFrame(Scene.camera);
					RwMatrix *matrix = RwFrameGetMatrix(frame);
					*RwMatrixGetPos(matrix) = st.activeCam.pos;
					*RwMatrixGetAt(matrix) = st.activeCam.forward;
					*RwMatrixGetUp(matrix) = st.activeCam.up;
					*RwMatrixGetRight(matrix) = -st.activeCam.right;
					RwMatrixUpdate(matrix);
					RwFrameUpdateObjects(frame);
					RwCameraSetNearClipPlane(Scene.camera, nearClip);
					RwCameraSetFarClipPlane(Scene.camera, farClip);
					RwCameraSetFogDistance(Scene.camera, std::min(farClip, CTimeCycle::GetFogStart()));
					CDraw::SetNearClipZ(nearClip);
					CDraw::SetFarClipZ(farClip);
					RwV2d window = { viewWindowX, viewWindowY };
					RwCameraSetViewWindow(Scene.camera, &window);
				}
				ApplyVulkanMonoscopicProjection(st.activeCam, viewWindowX, viewWindowY, nearClip, farClip);
			}else{
				ApplyMonoscopicCameraPose(st.activeCam, 0.12f, 1500.0f);
			}
			androidgame::VrPushDynamicLights();
			rw::vulkan::setPlayerInVehicle(
				(player != nil && (player->bInVehicle || NetGameSession::IsLocalPlayerPassenger())) ? 1 : 0);

			gFlatLoading.inMainFrame = true;
			RenderDebug::Check(rw::vulkan::beginFrame(target.image, target.layerView[0]), "Begin flat client frame");
			VrWorldLod::BeginFrame(androidgame::VrWorldLodMode());
			RendererSettings::ApplyFrame(false);
			rw::vulkan::setFogParams(
				androidgame::VrDistanceFogEnabled() ? CTimeCycle::GetFogStart() : 0.0f,
				androidgame::VrDistanceFogEnabled() ? 1500.0f : 0.0f);
			rw::vulkan::uploadFinishedMips();
			SetLightsWithTimeOfDayColour(Scene.world);
			CRenderer::ConstructRenderList();
			CHeli::SpecialHeliPreRender();
			CRenderer::PreRender();
			DoRWStuffStartOfFrame_Horizon(
				CTimeCycle::GetSkyTopRed(), CTimeCycle::GetSkyTopGreen(), CTimeCycle::GetSkyTopBlue(),
				CTimeCycle::GetSkyBottomRed(), CTimeCycle::GetSkyBottomGreen(), CTimeCycle::GetSkyBottomBlue(), 255);
			DefinedState();
			RenderScene();
			RenderEffects();

			// Render stock GTA III 2D overlays via the real re3 pipeline: HUD & radar,
			// subtitles (cutscenes & missions), big messages (WASTED/BUSTED/mission titles),
			// radio station names, garage & rampage messages, widescreen letterbox bars,
			// screen/splash fades, and post-fade overlays (help-box hints & pager).
			{
				const bool savedWantsHud = CHud::m_Wants_To_Draw_Hud;
				const int16 savedCamMode = TheCamera.Cams[TheCamera.ActiveCam].Mode;
				if(!st.overlays.gameplayHud || st.spectatorMode || flatCutsceneCam)
					CHud::m_Wants_To_Draw_Hud = false;
				if(flatScopeCamMode != CCam::MODE_NONE)
					TheCamera.Cams[TheCamera.ActiveCam].Mode = flatScopeCamMode;

				CSprite2d::InitPerFrame();
				CFont::InitPerFrame();
				if(!st.spectatorMode){
					rw::vulkan::setImmediate2DFullscreen(true, float(RsGlobal.width), float(RsGlobal.height));
					rw::vulkan::setIm2DSafeAreaScale(1.0f);
					Render2dStuff();
					rw::vulkan::setImmediate2DFullscreen(false, 0.0f, 0.0f);
				}
				if(st.overlays.screenFades)
					DoFade();
				if(!st.spectatorMode){
					rw::vulkan::setImmediate2DFullscreen(true, float(RsGlobal.width), float(RsGlobal.height));
					rw::vulkan::setIm2DSafeAreaScale(1.0f);
					Render2dStuffAfterFade();
					rw::vulkan::setImmediate2DFullscreen(false, 0.0f, 0.0f);
				}

				TheCamera.Cams[TheCamera.ActiveCam].Mode = savedCamMode;
				CHud::m_Wants_To_Draw_Hud = savedWantsHud;
			}

			RwCameraEndUpdate(Scene.camera);
			rw::vulkan::endFrame();
			gFlatLoading.inMainFrame = false;

			if(player != nil && hidPlayer){
				player->bIsVisible = prevPlayerVis;
			}

			Desktop::Settings().sideBySide = false;
			Desktop::Settings().eye = 0;
			Desktop::Present(target.image, target.arrayView, target.width, target.height, 0.0f, 2);
			Desktop::EndUi();

			st.lastFrameMs = std::chrono::duration<double, std::milli>(Clock::now() - frameStart).count();
			++rendered;
		}

		if(opts.frameLimit > 0 || opts.minSeconds > 0.0){
			const auto endSnap = NetGameSession::GetUiSnapshot();
			std::fprintf(stderr, "[FlatClient] name=%s frames=%u connected=%d maxSyncedEntities=%zu role=%u status=\"%s\"\n",
				opts.playerName.c_str(), rendered, everConnected ? 1 : 0, maxSyncedEntities,
				unsigned(endSnap.role), endSnap.statusText.c_str());
		}

		androidgame::SetFlatscreenLoadingFrameCallbacks(nullptr, nullptr);
		androidgame::SetFlatscreenHudOverrides(androidgame::FlatscreenHudOverrides{});
		gFlatLoading = {};
		NetGameSession::SetLocalSimulatedRigPose(nullptr);
		NetGameSession::Shutdown();
		androidgame::SetNonVrFlatscreenMode(false);
		Desktop::SetToolUi(nullptr);
		if(gameInitialized){
			CGame::ShutDown();
			gameInitialized = false;
		}
		if(engineInitialized){
			androidgame::Shutdown();
			engineInitialized = false;
		}
		target.Destroy();
		Desktop::ShutdownGpu();
		gpu.Close();
		gFlatClient = nullptr;
		return 0;
	}catch(...){
		androidgame::SetFlatscreenLoadingFrameCallbacks(nullptr, nullptr);
		androidgame::SetFlatscreenHudOverrides(androidgame::FlatscreenHudOverrides{});
		gFlatLoading = {};
		NetGameSession::SetLocalSimulatedRigPose(nullptr);
		NetGameSession::Shutdown();
		androidgame::SetNonVrFlatscreenMode(false);
		Desktop::SetToolUi(nullptr);
		if(gameInitialized){
			CGame::ShutDown();
			gameInitialized = false;
		}
		if(engineInitialized){
			androidgame::Shutdown();
			engineInitialized = false;
		}
		target.Destroy();
		Desktop::ShutdownGpu();
		gpu.Close();
		gFlatClient = nullptr;
		throw;
	}
}

} // namespace FlatClient
