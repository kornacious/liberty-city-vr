#include "common.h"
#include "FlatClientApp.h"
#include "DebugVulkan.h"
#include "DesktopMirror.h"
#include "RenderDebugCore.h"
#include "RendererSettings.h"
#include "VrWorldLod.h"
#include "android.h"
#include "platform_desktop.h"
#include "WorldSession.h"
#include "QuestUpstate.h"
#include "NetGameSession.h"
#include "client/FlatVrRigInput.h"
#include "XrMath.h"
#include "xr_vulkan_session.h"
#include "vulkan/rwvk.h"
#include "imgui.h"

#include "Camera.h"
#include "CutsceneMgr.h"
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
#include "Ped.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Pools.h"
#include "Radar.h"
#include "Renderer.h"
#include "Script.h"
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
		RwV2d window = {
			float(std::tan(double(cam.fovDeg) * 3.141592653589793 / 360.0)),
			float(std::tan(double(cam.fovDeg) * 3.141592653589793 / 360.0) * double(cam.height) / double(std::max(1, cam.width)))
		};
		RwCameraSetViewWindow(Scene.camera, &window);
	}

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

	bool showConnectPanel = true;
	bool showGameHud = true;
	bool firstPersonView = false; // Stock 3rd-person by default so Claude & weapons are visible!
	bool spectatorMode = false;   // F2: Free-Fly Spectator & 3D Entity-Owner Inspector
	bool noclipFlyMode = false;   // N: No-Clip + Free Fly for rapid cross-island testing
	bool prevNoclipFlyMode = false;
	int32 noclipVehPoolRef = -1;
	bool showEntityLabels = true;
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
	bool prevFKeys[7]{};
	bool prevNumKeys[10]{};
	bool starterWeaponsGiven = false;
	uint8_t prevWbState = WBSTATE_PLAYING;
	double lastFrameMs = 0.0;
	Clock::time_point startTime = Clock::now();

	uint32_t ElapsedMs() const
	{
		return static_cast<uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - startTime).count());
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

		if(!starterWeaponsGiven && NetGameSession::IsActive() && player->m_rwObject != nil){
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
					if(!starterWeaponsGiven){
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

		// Weapon firing along exact 3D camera pitch/yaw aim ray.
		const eWeaponType activeWep = player->GetWeapon()->m_eWeaponType;
		if(firing && playerCanAct && activeWep > WEAPONTYPE_UNARMED){
			const uint32_t cooldownMs =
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

		// 3D Floating Entity-Owner & Player Labels when in Spectator mode (or enabled in panel).
		if((spectatorMode || showEntityLabels) && snap.connected){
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
			// Crisp center aim crosshair when aiming or captured.
			const auto &in = Desktop::Input();
			const bool aiming = in.focused && !in.wantMouse && in.buttons[1];
			if(firstPersonView || aiming || mouseCaptured){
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

			if(snap.role == NetGameSession::SessionRole::Offline){
				if(ImGui::Button("Connect (Hard Reload)")){
					NetGameSession::SetLocalPlayerName(playerNameBuf);
					NetGameSession::RequestJoinWithReload(hostIpBuf, static_cast<uint16_t>(port));
				}
				ImGui::SameLine();
				if(ImGui::Button("Scan LAN")){
					NetGameSession::TriggerLanScan();
				}
			}else{
				if(ImGui::Button("Disconnect & Reload SP")){
					starterWeaponsGiven = false;
					NetGameSession::RequestDisconnectToSinglePlayerWithReload();
				}
			}

			ImGui::InputText("Room Code", roomCodeBuf, sizeof(roomCodeBuf));
			ImGui::SameLine();
			if(ImGui::Button("Join Code") && roomCodeBuf[0] != '\0'){
				NetGameSession::SetLocalPlayerName(playerNameBuf);
				NetGameSession::RequestJoinByRoomCodeWithReload(roomCodeBuf);
			}

			if(!snap.lanServers.empty() && snap.role == NetGameSession::SessionRole::Offline){
				ImGui::Separator();
				ImGui::Text("LAN Servers (%zu):", snap.lanServers.size());
				for(const auto &s : snap.lanServers){
					char label[128];
					std::snprintf(label, sizeof(label), "Join %s (%s %u/%u)",
						s.beacon.serverName.c_str(), s.beacon.roomCode.c_str(),
						unsigned(s.beacon.activePlayers), unsigned(s.beacon.maxPlayers));
					if(ImGui::Button(label)){
						NetGameSession::SetLocalPlayerName(playerNameBuf);
						NetGameSession::RequestJoinWithReload(s.hostIp, s.beacon.gamePort);
					}
				}
			}

			ImGui::Separator();
			ImGui::Checkbox("Stock GTA III HUD & Radar", &showGameHud);
			ImGui::Checkbox("First-Person View (V) [Off = Stock 3rd-Person]", &firstPersonView);
			if(ImGui::Checkbox("Free-Fly Spectator & Inspector (F2)", &spectatorMode) && spectatorMode)
				SyncSpectatorToPlayer();
			ImGui::Checkbox("No-Clip + Fly (N)", &noclipFlyMode);
			ImGui::Checkbox("Show 3D Entity-Owner Labels", &showEntityLabels);
			if(snap.connected && snap.selectedMode == lcvr::net::GameModeId::GtaRace){
				if(ImGui::Button("Reset Race Vehicle"))
					NetGameSession::ResetLocalRaceVehicle();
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
			ImGui::TextWrapped("Controls: WASD move, Shift sprint/boost, C crouch, N noclip+fly (Space/E up, Ctrl/Q down), RMB aim/pitch, LMB fire, 1-9 weapons, F driver, G passenger, V 3rd/1st cam, F1 panel, F2 spectator, F5-F11 stars (0-6).");

			if(!snap.scoreboard.empty()){
				ImGui::Separator();
				ImGui::Text("Scoreboard:");
				const bool showTeams = lcvr::net::IsTeamGameMode(snap.selectedMode) &&
					!lcvr::net::IsCooperativeMode(snap.selectedMode);
				for(const auto &r : snap.scoreboard){
					const char *tag = !showTeams ? "" :
						(snap.selectedMode == lcvr::net::GameModeId::CopsAndCrooks
							? ((r.teamId % 2u) == 0u ? "[CRK] " : "[COP] ")
							: ((r.teamId % 2u) == 0u ? "[RED] " : "[BLU] "));
					ImGui::Text("  %sP%u %-16s  K:%u D:%u  Score:%u",
						tag, unsigned(r.playerId), r.name.c_str(),
						unsigned(r.kills), unsigned(r.deaths), unsigned(r.score));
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

		// Boot standard GTA III singleplayer world first so main.scm allocates Players[0].m_pPed.
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		RenderDebug::Check(CGame::InitialiseOnceAfterRW(), "Initialize game services");
		Desktop::InitializeGameInput();
		RenderDebug::Check(CGame::Initialise("DATA\\GTA3.DAT"), "Initialize GTA III game world");
		gameInitialized = true;

		FrontEndMenuManager.m_bGameNotLoaded = false;
		FrontEndMenuManager.m_bMenuActive = false;
		CGame::playingIntro = false;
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
			Desktop::BeginUi();

			// Top-of-frame hard SP <-> MP world reload (exact same boundary as VR android.cpp).
			if(NetGameSession::HasPendingWorldTransition()){
				st.starterWeaponsGiven = false;
				st.noclipFlyMode = false;
				st.prevNoclipFlyMode = false;
				st.noclipVehPoolRef = -1;
				st.invincibleVehPoolRef = -1;
				NetGameSession::ExecutePendingWorldTransition();
				if(CPlayerPed *p = FindPlayerPed()){
					st.lookYaw = p->m_fRotationCur;
					if(st.spectatorMode) st.SyncSpectatorToPlayer();
				}
			}

			// Suppress stock pause/settings menu so flatscreen test client never pauses MP!
			FrontEndMenuManager.m_bMenuActive = false;
			CTimer::m_UserPause = false;
			CTimer::m_CodePause = false;
			CTimer::Update();
			RenderDebug::sessionTime = static_cast<long long>(st.ElapsedMs()) * 1000000LL;

			Desktop::UpdateGameInput();
			st.ApplyCameraAndControls(dt, st.ElapsedMs());

			// Step full native re3 simulation + VrScripting::OnGameTick() -> NetGameSession::Tick()!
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
				const CVector pivot = pPos + CVector(0.0f, 0.0f, eyeZ);
				CVector camPos = pivot;
				if(st.firstPersonView){
					prevPlayerVis = player->bIsVisible;
					player->bIsVisible = false;
					hidPlayer = true;
					st.activeCam.fovDeg = aiming ? 64.0f : 80.0f;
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

			ApplyMonoscopicCameraPose(st.activeCam, 0.12f, 1500.0f);

			RenderDebug::Check(rw::vulkan::beginFrame(target.image, target.layerView[0]), "Begin flat client frame");
			VrWorldLod::BeginFrame(androidgame::VrWorldLodMode());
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

			// Render authentic stock GTA III 2D HUD & Radar (health, armour, money, clock, wanted stars,
			// equipped weapon/ammo, and bottom-left minimap with blips) directly onto the flatscreen frame!
			if(st.showGameHud && !st.spectatorMode){
				RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void *)FALSE);
				RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void *)FALSE);
				RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void *)TRUE);
				RwRenderStateSet(rwRENDERSTATESRCBLEND, (void *)rwBLENDSRCALPHA);
				RwRenderStateSet(rwRENDERSTATEDESTBLEND, (void *)rwBLENDINVSRCALPHA);
				RwRenderStateSet(rwRENDERSTATEFOGENABLE, (void *)FALSE);
				RwRenderStateSet(rwRENDERSTATECULLMODE, (void *)rwCULLMODECULLNONE);
				rw::vulkan::setImmediate2DFullscreen(true, float(RsGlobal.width), float(RsGlobal.height));
				rw::vulkan::setIm2DSafeAreaScale(1.0f);
				CHud::Draw();
				CHud::DrawAfterFade();
				CFont::DrawFonts();
				rw::vulkan::setImmediate2DFullscreen(false, 0.0f, 0.0f);
			}

			RwCameraEndUpdate(Scene.camera);
			RendererSettings::ApplyFrame(false);
			rw::vulkan::setFogParams(
				androidgame::VrDistanceFogEnabled() ? CTimeCycle::GetFogStart() : 0.0f,
				androidgame::VrDistanceFogEnabled() ? 1500.0f : 0.0f);
			rw::vulkan::endFrame();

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
