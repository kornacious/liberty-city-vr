#include "common.h"
#include "FlatClientApp.h"
#include "DebugVulkan.h"
#include "DesktopMirror.h"
#include "RenderDebugCore.h"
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
#include "Frontend.h"
#include "Game.h"
#include "platform.h"
#include "crossplatform.h"
#include "main.h"
#include "ModelIndices.h"
#include "Pad.h"
#include "Ped.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Pools.h"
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

void ApplyMonoscopicCameraPose(const CVector &pos, const CVector &right, const CVector &forward, const CVector &up,
                               float fovDeg, int width, int height, float nearClip, float farClip)
{
	TheCamera.GetMatrix().GetRight() = -right;
	TheCamera.GetMatrix().GetForward() = forward;
	TheCamera.GetMatrix().GetUp() = up;
	TheCamera.GetMatrix().GetPosition() = pos;
	TheCamera.m_vecGameCamPos = pos;
	TheCamera.Cams[TheCamera.ActiveCam].Source = pos;
	TheCamera.Cams[TheCamera.ActiveCam].Front = forward;
	TheCamera.Cams[TheCamera.ActiveCam].Up = up;
	TheCamera.Cams[TheCamera.ActiveCam].FOV = fovDeg;
	CDraw::SetFOV(fovDeg);
	CDraw::SetAspectRatio(float(width) / float(std::max(1, height)));
	TheCamera.CalculateDerivedValues();

	if(Scene.camera != nil){
		RwFrame *frame = RwCameraGetFrame(Scene.camera);
		RwMatrix *matrix = RwFrameGetMatrix(frame);
		*RwMatrixGetPos(matrix) = pos;
		*RwMatrixGetAt(matrix) = forward;
		*RwMatrixGetUp(matrix) = up;
		*RwMatrixGetRight(matrix) = -right;
		RwMatrixUpdate(matrix);
		RwFrameUpdateObjects(frame);
		RwCameraSetNearClipPlane(Scene.camera, nearClip);
		RwCameraSetFarClipPlane(Scene.camera, farClip);
		RwCameraSetFogDistance(Scene.camera, std::min(farClip, CTimeCycle::GetFogStart()));
		CDraw::SetNearClipZ(nearClip);
		CDraw::SetFarClipZ(farClip);
		RwV2d window = {
			float(std::tan(double(fovDeg) * 3.141592653589793 / 360.0)),
			float(std::tan(double(fovDeg) * 3.141592653589793 / 360.0) * double(height) / double(std::max(1, width)))
		};
		RwCameraSetViewWindow(Scene.camera, &window);
	}

	rw::vulkan::setFirstPersonAnchor(nullptr, 0, 0, 0);
	rw::vulkan::clearFirstPersonEyePoses();
	float origin[3] = {}, identity[4] = { 0, 0, 0, 1 };
	rw::vulkan::setHeadPose(origin, 0, identity);
	XrMath::Mat4 vp[2];
	const float half = float(double(fovDeg) * 3.141592653589793 / 360.0);
	const float vertical = std::atan(std::tan(half) * float(height) / float(std::max(1, width)));
	const XrFovf xrFov{ -half, half, vertical, -vertical };
	for(int i = 0; i < 2; ++i){
		XrPosef pose{};
		pose.orientation.w = 1.0f;
		vp[i] = XrMath::multiply(
			XrMath::projectionFromFov(xrFov, nearClip, farClip),
			XrMath::viewFromPose(pose));
	}
	rw::vulkan::setStereoViewProjection(vp[0].m, vp[1].m);
	rw::vulkan::setSgsrHorizontalFovDegrees(fovDeg);
}

void GiveStarterTestWeapons(CPlayerPed *player)
{
	if(player == nil) return;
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
		outRearHalf = DotProduct(rel, best->GetForward()) < 0.0f;
	}
	return best;
}

struct FlatClientState {
	StartupOptions opts;
	char hostIpBuf[64]{};
	int port = kDefaultGamePort;
	char playerNameBuf[32]{};
	char roomCodeBuf[24]{};

	bool showHud = true;
	bool firstPersonView = true;
	bool mouseCaptured = false;
	bool crouchToggled = false;
	FlatHandMode handMode = FlatHandMode::RightHand;

	float lookYaw = 0.0f;
	float lookPitch = 0.0f;
	uint32_t lastFireMs = 0;
	bool prevTab = false;
	bool prevKeyV = false;
	bool prevKeyH = false;
	bool prevKeyC = false;
	bool prevKeyG = false;
	bool prevKeyF = false;
	bool prevKeyP = false;
	bool prevFKeys[7]{};
	bool prevNumKeys[10]{};
	bool starterWeaponsGiven = false;
	double lastFrameMs = 0.0;
	Clock::time_point startTime = Clock::now();
	uint32_t sessionConnectCount = 0;

	uint32_t ElapsedMs() const
	{
		return static_cast<uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - startTime).count());
	}

	void ApplyCameraAndControls(double dt, uint32_t nowMs)
	{
		CPlayerPed *player = FindPlayerPed();
		if(player == nil)
			return;

		if(!starterWeaponsGiven && NetGameSession::IsActive()){
			GiveStarterTestWeapons(player);
			starterWeaponsGiven = true;
		}

		const auto &in = Desktop::Input();
		auto edgeKey = [&](int key, bool &prev) -> bool {
			const bool cur = in.focused && !in.wantKeyboard && in.keys[key];
			const bool pressed = cur && !prev;
			prev = cur;
			return pressed;
		};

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
		if(edgeKey('V', prevKeyV)) firstPersonView = !firstPersonView;
		if(edgeKey('H', prevKeyH)){
			handMode = static_cast<FlatHandMode>((static_cast<int>(handMode) + 1) % 3);
		}
		if(edgeKey('C', prevKeyC)) crouchToggled = !crouchToggled;
		if(edgeKey('P', prevKeyP)) NetGameSession::SendTacticalPingAtAimOrPos();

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
				if(!starterWeaponsGiven){
					GiveStarterTestWeapons(player);
					starterWeaponsGiven = true;
				}
				player->SetCurrentWeapon(kWeaponHotkeys[k - 1]);
			}
		}

		// F5..F10 quick wanted stars 0..6 for fast police/escalation testing.
		for(int f = 0; f < 6; ++f){
			const int sdlKey = Desktop::Key_F5 + f;
			if(edgeKey(sdlKey, prevFKeys[f])){
				if(player->m_pWanted != nil){
					const int targetStars = (f == 0) ? 0 : (f + 1);
					player->m_pWanted->SetWantedLevel(targetStars);
				}
			}
		}

		// Mouse look whenever captured or holding RMB outside ImGui.
		const bool lookActive = in.focused && (mouseCaptured || (!in.wantMouse && in.buttons[1]));
		if(lookActive){
			constexpr float kSens = 0.0028f;
			lookYaw = flat_math::WrapAngle(lookYaw - in.deltaX * kSens);
			lookPitch = std::clamp(lookPitch - in.deltaY * kSens, -1.20f, 1.20f);
		}

		const bool isPassenger = NetGameSession::IsLocalPlayerPassenger();
		const bool inVehDriver = player->bInVehicle && !isPassenger;

		// Passenger enter/exit with G.
		if(edgeKey('G', prevKeyG)){
			if(isPassenger){
				NetGameSession::RequestLeavePassengerSeat();
			}else if(!inVehDriver){
				bool rightSide = true, rearHalf = false;
				if(CVehicle *veh = FindNearestVehicleForPlayer(player->GetPosition(), 5.5f, rightSide, rearHalf)){
					NetGameSession::OnExteriorDoorGrabTriggered(veh, rightSide, rearHalf);
				}
			}
		}

		// Driver enter/exit with F (also exits passenger if pressed while passenger).
		if(edgeKey('F', prevKeyF)){
			if(isPassenger){
				NetGameSession::RequestLeavePassengerSeat();
			}else if(inVehDriver && player->m_pMyVehicle != nil){
				player->SetObjective(OBJECTIVE_LEAVE_CAR, player->m_pMyVehicle);
			}else if(!inVehDriver){
				bool rightSide = false, rearHalf = false;
				if(CVehicle *veh = FindNearestVehicleForPlayer(player->GetPosition(), 5.5f, rightSide, rearHalf)){
					player->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, veh);
				}
			}
		}

		// Direct smooth first-person WASD locomotion on foot when not driving/passenger.
		const bool allowControls = in.focused && !in.wantKeyboard;
		const bool aiming = allowControls && !in.wantMouse && in.buttons[1];
		const bool firing = allowControls && !in.wantMouse && in.buttons[0] && (mouseCaptured || aiming);

		if(allowControls && !inVehDriver && !isPassenger && !player->DyingOrDead()){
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
				player->m_fRotationCur = lookYaw;
				player->m_fRotationDest = lookYaw;
				player->SetHeading(lookYaw);
			}else if(aiming || firing){
				player->m_fRotationCur = lookYaw;
				player->m_fRotationDest = lookYaw;
				player->SetHeading(lookYaw);
			}
			player->bIsDucking = crouchToggled;
		}else if(allowControls && inVehDriver && player->m_pMyVehicle != nil){
			// Feed standard driving controls into CPad::GetPad(0) via Desktop::UpdateGameInput()!
			// Also sync lookYaw gently to vehicle heading unless player is looking around.
			if(!lookActive){
				const CVector vf = player->m_pMyVehicle->GetForward();
				lookYaw = std::atan2(-vf.x, vf.y);
			}
		}

		// Weapon firing (simulated VR trigger -> real weapon hit + network WeaponFireEvent).
		const eWeaponType activeWep = player->GetWeapon()->m_eWeaponType;
		if(firing && !player->DyingOrDead() && activeWep > WEAPONTYPE_UNARMED){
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
				CVector fireEnd(origin.x + dir.x * 90.0f, origin.y + dir.y * 90.0f, origin.z + dir.z * 90.0f);
				player->GetWeapon()->Fire(player, &fireStart);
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
				(void)fireEnd;
			}
		}

		// Publish simulated 6DoF VR rig pose to NetGameSession so remote VR players & Studio see
		// our head look, aiming hands, left/right/dual-wield, steering wheel grip, and drive-by!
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
		(void)dt;
	}

	void DrawUi()
	{
		if(!showHud)
			return;
		const auto snap = NetGameSession::GetUiSnapshot();
		CPlayerPed *player = FindPlayerPed();

		ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(390, 420), ImGuiCond_FirstUseEver);
		if(ImGui::Begin("LCVR Flatscreen Test Client (Non-VR)", &showHud)){
			ImGui::Text("Status: %s | Frame: %.2f ms", snap.statusText.c_str(), lastFrameMs);
			if(snap.connected){
				ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f),
					"CONNECTED | Room: %s | Players: %u/%u | Synced: %zu",
					snap.roomCode.empty() ? "----" : snap.roomCode.c_str(),
					unsigned(snap.activePlayers), unsigned(snap.maxPlayers), snap.syncedEntityCount);
			}
			ImGui::Separator();

			ImGui::InputText("Player Name", playerNameBuf, sizeof(playerNameBuf));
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
			ImGui::Text("Simulated 6DoF VR Rig & Controls:");
			ImGui::Checkbox("First-Person Simulated VR View (V)", &firstPersonView);
			ImGui::Text("Hand Mode (H): %s | Mouse Capture (Tab): %s",
				FlatHandModeName(handMode), mouseCaptured ? "CAPTURED" : "FREE");
			if(player != nil){
				const CVector p = player->GetPosition();
				const int stars = (player->m_pWanted != nil) ? player->m_pWanted->GetWantedLevel() : 0;
				ImGui::Text("Pos: (%.1f, %.1f, %.1f) | HP: %.0f | Stars: %d | Seat: %u",
					p.x, p.y, p.z, player->m_fHealth, stars, unsigned(snap.localVehicleSeat));
			}
			ImGui::TextWrapped("WASD move, Shift sprint, C crouch, RMB aim/laser, LMB fire, 1-9 weapons, F driver car, G passenger seat, H hand mode, V 1st/3rd cam, F5-F10 wanted stars.");

			if(!snap.scoreboard.empty()){
				ImGui::Separator();
				ImGui::Text("Scoreboard:");
				for(const auto &r : snap.scoreboard){
					ImGui::Text("  P%u %-16s  K:%u D:%u  Score:%u",
						unsigned(r.playerId), r.name.c_str(),
						unsigned(r.kills), unsigned(r.deaths), unsigned(r.score));
				}
			}
		}
		ImGui::End();

		// Minimal center crosshair when in First-Person Simulated VR mode.
		if(firstPersonView){
			const ImGuiIO &io = ImGui::GetIO();
			ImDrawList *dl = ImGui::GetOverlayDrawList();
			const ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
			const ImU32 col = IM_COL32(255, 255, 255, 190);
			dl->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x + 8, c.y), col, 1.5f);
			dl->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y + 8), col, 1.5f);
		}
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
		auto &o = Desktop::Settings();
		o.panel = true;
		o.statistics = false;
		o.capture = false;
		o.fitSource = true;
		o.vsync = true;
		o.eye = 0;
		o.sideBySide = false;

		SDL_Window *win = static_cast<SDL_Window *>(Desktop::WindowHandle());
		SDL_SetWindowResizable(win, true);
		SDL_SetWindowSize(win, renderSettings.windowWidth, renderSettings.windowHeight);
		const std::string title = "Liberty City VR — Flatscreen Test Client (" + opts.playerName + ")";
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
		}

		NetGameSession::SetLocalPlayerName(opts.playerName);
		NetGameSession::TriggerLanScan();
		if(opts.autoConnect){
			NetGameSession::RequestJoinWithReload(opts.connectIp, opts.connectPort);
		}

		Desktop::SetToolUi(DrawFlatClientUiCallback);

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
			st.showHud = Desktop::Settings().panel;
			Desktop::BeginUi();

			// Top-of-frame hard SP <-> MP world reload (exact same boundary as VR android.cpp).
			if(NetGameSession::HasPendingWorldTransition()){
				st.starterWeaponsGiven = false;
				NetGameSession::ExecutePendingWorldTransition();
				if(CPlayerPed *p = FindPlayerPed())
					st.lookYaw = p->m_fRotationCur;
			}

			CTimer::m_UserPause = false;
			CTimer::m_CodePause = false;
			CTimer::Update();
			RenderDebug::sessionTime = static_cast<long long>(st.ElapsedMs()) * 1000000LL;

			Desktop::UpdateGameInput();
			st.ApplyCameraAndControls(dt, st.ElapsedMs());

			// Step full native re3 simulation + VrScripting::OnGameTick() -> NetGameSession::Tick() + DMAudio!
			CGame::Process();

			if(NetGameSession::IsLocalPlayerPassenger()){
				NetGameSession::SyncLocalPassengerSeatPose(true);
			}

			const auto snap = NetGameSession::GetUiSnapshot();
			if(snap.connected){
				everConnected = true;
				maxSyncedEntities = std::max(maxSyncedEntities, snap.syncedEntityCount);
			}

			// Compute monoscopic render camera (First-Person Simulated VR POV or 3rd-Person Chase).
			CPlayerPed *player = FindPlayerPed();
			bool prevPlayerVis = true;
			if(player != nil){
				const CVector pPos = player->GetPosition();
				const bool seated = player->bInVehicle || NetGameSession::IsLocalPlayerPassenger();
				const float eyeZ = seated ? 0.50f : (st.crouchToggled ? 0.27f : 0.62f);
				const Vec3 fwdV = flat_math::ForwardFromYawPitch(st.lookYaw, st.lookPitch);
				const CVector forward(fwdV.x, fwdV.y, fwdV.z);
				CVector right = CrossProduct(forward, CVector(0.0f, 0.0f, 1.0f));
				if(right.MagnitudeSqr() > 1e-6f) right.Normalise();
				else right = CVector(1.0f, 0.0f, 0.0f);
				CVector up = CrossProduct(right, forward);
				up.Normalise();

				CVector camPos = pPos + CVector(0.0f, 0.0f, eyeZ);
				if(st.firstPersonView){
					prevPlayerVis = player->bIsVisible;
					player->bIsVisible = false;
				}else{
					camPos = camPos - forward * (seated ? 5.8f : 3.6f) + CVector(0.0f, 0.0f, seated ? 1.8f : 0.8f);
				}

				ApplyMonoscopicCameraPose(
					camPos, right, forward, up,
					st.firstPersonView ? 82.0f : 70.0f,
					renderSettings.width, renderSettings.height,
					0.12f, 1500.0f);
			}

			RenderDebug::Check(rw::vulkan::beginFrame(target.image, target.layerView[0]), "Begin flat client frame");
			DoRWStuffStartOfFrame_Horizon(CTimeCycle::GetSkyTopRed(), CTimeCycle::GetSkyTopGreen(), CTimeCycle::GetSkyTopBlue(),
				CTimeCycle::GetSkyBottomRed(), CTimeCycle::GetSkyBottomGreen(), CTimeCycle::GetSkyBottomBlue(), 255);
			DefinedState();
			CRenderer::ConstructRenderList();
			CRenderer::PreRender();
			RenderScene();
			RenderEffects();
			RwCameraEndUpdate(Scene.camera);
			rw::vulkan::endFrame();

			if(player != nil && st.firstPersonView){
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
