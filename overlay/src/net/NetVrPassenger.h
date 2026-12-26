#pragma once
#ifndef LIBERTYVR_NET_VR_PASSENGER_H
#define LIBERTYVR_NET_VR_PASSENGER_H

#include "NetQuantize.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lcvr::net {

enum class VehicleDoorSide : uint8_t {
	DriverLeft = 0,
	PassengerRight = 1,
	RearLeft = 2,
	RearRight = 3
};

inline constexpr uint8_t PreferredSeatForDoorGrab(VehicleDoorSide side)
{
	switch(side){
	case VehicleDoorSide::DriverLeft:     return 0;
	case VehicleDoorSide::PassengerRight: return 1;
	case VehicleDoorSide::RearLeft:       return 2;
	case VehicleDoorSide::RearRight:      return 3;
	}
	return 0;
}

inline constexpr VehicleDoorSide DoorSideForSeat(uint8_t seatIndex)
{
	switch(seatIndex){
	case 0: return VehicleDoorSide::DriverLeft;
	case 1: return VehicleDoorSide::PassengerRight;
	case 2: return VehicleDoorSide::RearLeft;
	case 3: return VehicleDoorSide::RearRight;
	default: return VehicleDoorSide::PassengerRight;
	}
}

inline constexpr bool ShouldAutoBoardFriendlyPassenger(bool isTeamMode,
                                                       uint8_t localTeamId,
                                                       uint8_t driverTeamId,
                                                       bool driverIsOtherPlayer)
{
	return isTeamMode && driverIsOtherPlayer && localTeamId == driverTeamId;
}

// Singleplayer VR multi-door passenger boarding policy:
// - Left-front door always lets native GTA III hijack/enter as driver.
// - Front-right / rear-left / rear-right doors board as passenger (respecting 2-door vs 4-door seats),
//   enabling NPC ride-alongs in taxis, civilian traffic, cop cars, and gang cars.
// - Protects main.scm story missions: grabbing the front-right door of an unoccupied MISSION_VEHICLE
//   while on a mission falls through to native driver entry so story scripts never soft-lock.
inline constexpr bool ResolveSinglePlayerPassengerSeat(bool isCar,
                                                       bool isWrecked,
                                                       bool grabbedRightSide,
                                                       bool grabbedRear,
                                                       bool onMission,
                                                       bool isMissionVehicle,
                                                       bool hasNpcDriver,
                                                       uint8_t maxSeats,
                                                       bool supportsRearSeats,
                                                       uint8_t &outSeat)
{
	outSeat = 7u;
	if(!isCar || isWrecked || maxSeats <= 1u)
		return false;
	const bool wantRear = grabbedRear && supportsRearSeats;
	if(!grabbedRightSide && !wantRear)
		return false; // Left-front door -> normal driver entry
	if(onMission && isMissionVehicle && !hasNpcDriver && !wantRear)
		return false; // Protect empty mission car front-right slide-across in story missions
	uint8_t seat = wantRear
		? (grabbedRightSide ? 3u : 2u)
		: 1u;
	if(seat >= maxSeats)
		seat = 1u;
	outSeat = seat;
	return true;
}

struct CurbDragRecoveryPolicy {
	bool lockHorizonCamera = true;         // Suppress pitch/roll HMD tilt during curb eject, drag-out & get-up
	bool useAnimatedGetUp = true;          // Play full ANIM_STD_GET_UP recovery after being pulled to curb
	uint32_t pullerPostHoldMs = 1250u;     // Grace window before puller resumes attacking on curb
	bool keepPedUprightDuringSlide = true; // Keep ped matrix level during curb exit/drag glide
};

inline constexpr CurbDragRecoveryPolicy EvaluateCurbDragRecoveryPolicy(bool comfortEnabled)
{
	if(comfortEnabled)
		return { true, true, 1250u, true };
	return { false, false, 0u, false };
}

struct PassengerSeatPose {
	Vec3 worldPos{};
	Vec3 right{ 1.0f, 0.0f, 0.0f };
	Vec3 forward{ 0.0f, 1.0f, 0.0f };
	Vec3 up{ 0.0f, 0.0f, 1.0f };
	Vec3 horizonRight{ 1.0f, 0.0f, 0.0f };
	Vec3 horizonForward{ 0.0f, 1.0f, 0.0f };
	float horizonYawRad = 0.0f;
	uint8_t seatIndex = 0;
};

// Computes world-space cabin seat anchor for driver (0), front-right shotgun (1),
// rear-left (2), and rear-right (3) passengers inside a 4-seat GTA III vehicle.
// Optional frontSeatOverride supplies CVehicleModelInfo::GetFrontSeatPosn() so low sports
// cars and tall vans seat passengers at the exact cabin height/offset.
inline PassengerSeatPose ComputePassengerSeatWorldPose(const Vec3 &vehPos,
                                                       const Vec3 &vehRight,
                                                       const Vec3 &vehFwd,
                                                       const Vec3 &vehUp,
                                                       uint8_t seatIndex,
                                                       const Vec3 *frontSeatOverride = nullptr)
{
	const float absX = (frontSeatOverride != nullptr && std::fabs(frontSeatOverride->x) > 0.05f)
		? std::fabs(frontSeatOverride->x) : 0.46f;
	const float frontY = (frontSeatOverride != nullptr) ? frontSeatOverride->y : 0.12f;
	const float frontZ = (frontSeatOverride != nullptr) ? (frontSeatOverride->z + 0.08f) : 0.32f;

	float localR = -absX;
	float localF = frontY;
	float localU = frontZ;

	switch(seatIndex){
	case 0: localR = -absX; localF = frontY;         localU = frontZ;         break; // Driver
	case 1: localR =  absX; localF = frontY;         localU = frontZ;         break; // Front-right shotgun
	case 2: localR = -absX; localF = frontY - 0.80f; localU = frontZ + 0.02f; break; // Rear-left
	case 3: localR =  absX; localF = frontY - 0.80f; localU = frontZ + 0.02f; break; // Rear-right
	default: break;
	}

	PassengerSeatPose out{};
	out.seatIndex = seatIndex < 4 ? seatIndex : 1;
	out.right = vehRight;
	out.forward = vehFwd;
	out.up = vehUp;
	out.worldPos = {
		vehPos.x + vehRight.x * localR + vehFwd.x * localF + vehUp.x * localU,
		vehPos.y + vehRight.y * localR + vehFwd.y * localF + vehUp.y * localU,
		vehPos.z + vehRight.z * localR + vehFwd.z * localF + vehUp.z * localU
	};

	// Horizon-level horizontal basis (zero pitch/roll tilt into passenger HMD even on steep ramps).
	const float horizLen = std::hypot(vehFwd.x, vehFwd.y);
	if(horizLen > 1e-4f){
		out.horizonForward = { vehFwd.x / horizLen, vehFwd.y / horizLen, 0.0f };
		out.horizonRight = { out.horizonForward.y, -out.horizonForward.x, 0.0f };
		out.horizonYawRad = std::atan2(-out.horizonForward.x, out.horizonForward.y);
	}
	return out;
}

struct ComfortEjectPose {
	Vec3 worldPos{};
	float preservedYawRad = 0.0f;
	float pitchRad = 0.0f; // Always 0: never force-tilt VR horizon on carjack/eject
	float rollRad = 0.0f;  // Always 0: never force-roll VR horizon on carjack/eject
};

// Places an exiting or PvP-carjacked VR occupant cleanly on the adjacent curb while
// strictly preserving their current horizontal yaw and zero horizon pitch/roll.
inline ComfortEjectPose ComputeCurbEjectPose(const Vec3 &vehPos,
                                             const Vec3 &vehRight,
                                             const Vec3 &vehUp,
                                             uint8_t previousSeat,
                                             float victimCurrentYawRad)
{
	const bool rightSide = (previousSeat == 1 || previousSeat == 3);
	const float lateralSign = rightSide ? 1.45f : -1.45f;
	ComfortEjectPose out{};
	out.worldPos = {
		vehPos.x + vehRight.x * lateralSign + vehUp.x * 0.15f,
		vehPos.y + vehRight.y * lateralSign + vehUp.y * 0.15f,
		vehPos.z + vehRight.z * lateralSign + vehUp.z * 0.15f
	};
	out.preservedYawRad = victimCurrentYawRad;
	out.pitchRad = 0.0f;
	out.rollRad = 0.0f;
	return out;
}

// Computes vehicle-local door-side standing/curb offset directly beside the occupied seat's door
// (using actual vehicle half-width + door clearance and front/rear seat fore-aft Y).
inline Vec3 ComputeDoorSideExitLocalOffset(uint8_t seatIndex,
                                           float vehHalfWidth,
                                           const Vec3 *frontSeatOverride = nullptr,
                                           float doorClearanceMeters = 0.46f)
{
	const bool rightSide = (seatIndex == 1 || seatIndex == 3);
	const float halfW = std::clamp(vehHalfWidth, 0.70f, 1.35f);
	const float frontY = (frontSeatOverride != nullptr) ? frontSeatOverride->y : 0.12f;
	const float frontZ = (frontSeatOverride != nullptr) ? frontSeatOverride->z : 0.15f;
	const float localX = (rightSide ? 1.0f : -1.0f) * (halfW + doorClearanceMeters);
	const float localY = (seatIndex >= 2) ? (frontY - 0.80f) : frontY;
	return { localX, localY, frontZ + 0.04f };
}

struct PassengerTransitionEval {
	float slideAlpha = 0.0f; // 0 = start pose, 1 = end pose
	float doorOpenRatio = 0.0f; // 0 = closed, 1 = fully swung open
	bool openingDoorPhase = false;
	bool completed = false;
};

// Pure-math timing curve for smooth animated VR passenger boarding (0.78 s total):
//  - 0.00..0.24 s: door swings open 0->1 while ped aligns at door threshold
//  - 0.24..0.78 s: ped climbs & slides smoothly into the passenger seat (stopping on seat 1..3!)
//  - 0.62..0.88 s: door swings shut 1->0
inline PassengerTransitionEval EvaluatePassengerEnterTransition(float elapsedSec)
{
	constexpr float kOpenDoorSec = 0.24f;
	constexpr float kEnterEndSec = 0.78f;
	constexpr float kDoorCloseStartSec = 0.62f;
	constexpr float kDoorCloseEndSec = 0.88f;

	PassengerTransitionEval out{};
	const float t = std::max(0.0f, elapsedSec);
	if(t < kOpenDoorSec){
		const float u = t / kOpenDoorSec;
		out.openingDoorPhase = true;
		out.slideAlpha = 0.0f;
		out.doorOpenRatio = u * u * (3.0f - 2.0f * u);
		out.completed = false;
		return out;
	}
	const float uSlide = std::clamp((t - kOpenDoorSec) / (kEnterEndSec - kOpenDoorSec), 0.0f, 1.0f);
	out.slideAlpha = uSlide * uSlide * (3.0f - 2.0f * uSlide);
	if(t < kDoorCloseStartSec){
		out.doorOpenRatio = 1.0f;
	}else{
		const float uClose = std::clamp((t - kDoorCloseStartSec) / (kDoorCloseEndSec - kDoorCloseStartSec), 0.0f, 1.0f);
		out.doorOpenRatio = 1.0f - (uClose * uClose * (3.0f - 2.0f * uClose));
	}
	out.completed = (t >= kEnterEndSec);
	return out;
}

// Pure-math timing curve for smooth animated VR passenger exit (0.52 s total):
//  - 0.00..0.16 s: door swings open 0->1
//  - 0.10..0.52 s: ped steps smoothly from seat directly beside the open door
inline PassengerTransitionEval EvaluatePassengerExitTransition(float elapsedSec)
{
	constexpr float kOpenDoorSec = 0.16f;
	constexpr float kSlideStartSec = 0.08f;
	constexpr float kExitEndSec = 0.52f;

	PassengerTransitionEval out{};
	const float t = std::max(0.0f, elapsedSec);
	const float uDoor = std::clamp(t / kOpenDoorSec, 0.0f, 1.0f);
	out.doorOpenRatio = uDoor * uDoor * (3.0f - 2.0f * uDoor);
	out.openingDoorPhase = (t < kSlideStartSec);
	const float uSlide = std::clamp((t - kSlideStartSec) / (kExitEndSec - kSlideStartSec), 0.0f, 1.0f);
	out.slideAlpha = uSlide * uSlide * (3.0f - 2.0f * uSlide);
	out.completed = (t >= kExitEndSec);
	return out;
}

// Smooth VR passenger cabin comfort filter:
// 1. Performs a 280 ms cubic-eased door-entry glide from curb/door threshold into the cabin seat.
// 2. Absorbs high-frequency potholes, curb bumps, and remote vehicle snapshot vertical micro-jitter
//    while hard-clamping lateral lag <= 0.16 m so fast turns never clip the passenger outside the door.
class PassengerComfortFilter {
public:
	static constexpr float kEnterGlideDurationSec = 0.28f;
	static constexpr float kMaxXyLagMeters = 0.16f;
	static constexpr float kMaxZLagMeters = 0.22f;

	void Reset()
	{
		initialized_ = false;
		entering_ = false;
		enterElapsedSec_ = 0.0f;
		enterStartPos_ = {};
		filteredPos_ = {};
	}

	void BeginEnterTransition(const Vec3 &startWorldPos)
	{
		initialized_ = true;
		entering_ = true;
		enterElapsedSec_ = 0.0f;
		enterStartPos_ = startWorldPos;
		filteredPos_ = startWorldPos;
	}

	bool IsEntering() const { return entering_; }

	Vec3 Update(const Vec3 &targetSeatPos, float dtSec)
	{
		const float dt = std::clamp(dtSec, 0.001f, 0.1f);
		if(!initialized_){
			initialized_ = true;
			entering_ = false;
			filteredPos_ = targetSeatPos;
			return filteredPos_;
		}

		if(entering_){
			enterElapsedSec_ += dt;
			const float u = std::clamp(enterElapsedSec_ / kEnterGlideDurationSec, 0.0f, 1.0f);
			// Smoothstep cubic ease-in-out: zero acceleration jerk at start & seat arrival.
			const float s = u * u * (3.0f - 2.0f * u);
			filteredPos_.x = enterStartPos_.x + (targetSeatPos.x - enterStartPos_.x) * s;
			filteredPos_.y = enterStartPos_.y + (targetSeatPos.y - enterStartPos_.y) * s;
			filteredPos_.z = enterStartPos_.z + (targetSeatPos.z - enterStartPos_.z) * s;
			if(u >= 1.0f)
				entering_ = false;
			return filteredPos_;
		}

		// Snap on large teleports (> 6 m) such as vehicle respawn/reset.
		const float dx0 = targetSeatPos.x - filteredPos_.x;
		const float dy0 = targetSeatPos.y - filteredPos_.y;
		const float dz0 = targetSeatPos.z - filteredPos_.z;
		if(dx0 * dx0 + dy0 * dy0 + dz0 * dz0 > 36.0f){
			filteredPos_ = targetSeatPos;
			return filteredPos_;
		}

		const float alphaXY = 1.0f - std::exp(-dt / 0.032f);
		const float alphaZ = 1.0f - std::exp(-dt / 0.095f);
		filteredPos_.x += dx0 * alphaXY;
		filteredPos_.y += dy0 * alphaXY;
		filteredPos_.z += dz0 * alphaZ;

		// Hard cabin bounds keep the passenger squarely inside the seat during sharp high-speed drifts.
		const float lagX = filteredPos_.x - targetSeatPos.x;
		const float lagY = filteredPos_.y - targetSeatPos.y;
		const float lagXY = std::hypot(lagX, lagY);
		if(lagXY > kMaxXyLagMeters){
			const float scale = kMaxXyLagMeters / lagXY;
			filteredPos_.x = targetSeatPos.x + lagX * scale;
			filteredPos_.y = targetSeatPos.y + lagY * scale;
		}
		const float lagZ = std::clamp(filteredPos_.z - targetSeatPos.z, -kMaxZLagMeters, kMaxZLagMeters);
		filteredPos_.z = targetSeatPos.z + lagZ;
		return filteredPos_;
	}

private:
	bool initialized_ = false;
	bool entering_ = false;
	float enterElapsedSec_ = 0.0f;
	Vec3 enterStartPos_{};
	Vec3 filteredPos_{};
};

struct DriveByShotGeometry {
	Vec3 muzzlePos{};
	Vec3 aimDir{ 0.0f, 1.0f, 0.0f };
};

// Computes exterior window muzzle position & normalized aim direction for button drive-by Uzi
// shots (buttonDir: 0 = forward, 1 = left window, 2 = right window), clearing the car hull so
// tracers and lag-compensated hitscan rays never strike the shooter's own door frame.
inline DriveByShotGeometry ComputeDriveByMuzzleAndDir(const Vec3 &vehPos,
                                                      const Vec3 &vehRight,
                                                      const Vec3 &vehFwd,
                                                      const Vec3 &vehUp,
                                                      uint8_t seatIndex,
                                                      int buttonDir)
{
	DriveByShotGeometry out{};
	Vec3 dir = vehFwd;
	float sideOff = (seatIndex == 1 || seatIndex == 3) ? 1.10f : -1.10f;
	float fwdOff = (seatIndex >= 2) ? -0.45f : 0.25f;

	if(buttonDir == 1){
		dir = { -vehRight.x, -vehRight.y, -vehRight.z };
		sideOff = -1.15f;
	}else if(buttonDir == 2){
		dir = vehRight;
		sideOff = 1.15f;
	}else{
		dir = vehFwd;
		fwdOff = 1.65f;
	}

	const float dlen = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
	if(dlen > 1e-5f)
		out.aimDir = { dir.x / dlen, dir.y / dlen, dir.z / dlen };

	out.muzzlePos = {
		vehPos.x + vehRight.x * sideOff + vehFwd.x * fwdOff + vehUp.x * 0.42f,
		vehPos.y + vehRight.y * sideOff + vehFwd.y * fwdOff + vehUp.y * 0.42f,
		vehPos.z + vehRight.z * sideOff + vehFwd.z * fwdOff + vehUp.z * 0.42f
	};
	return out;
}

// VR passengers (seat 1..3) are not holding a steering wheel and therefore retain full
// access to dual-wielding, two-handed rifles/shotguns/SMGs, and throwables out the window.
inline constexpr bool AllowsFullPassengerVrArsenal(bool isMultiplayerPassenger)
{
	return isMultiplayerPassenger;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_VR_PASSENGER_H
