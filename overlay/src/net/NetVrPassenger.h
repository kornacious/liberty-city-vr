#pragma once
#ifndef LIBERTYVR_NET_VR_PASSENGER_H
#define LIBERTYVR_NET_VR_PASSENGER_H

#include "NetQuantize.h"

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

struct PassengerSeatPose {
	Vec3 worldPos{};
	Vec3 right{ 1.0f, 0.0f, 0.0f };
	Vec3 forward{ 0.0f, 1.0f, 0.0f };
	Vec3 up{ 0.0f, 0.0f, 1.0f };
	uint8_t seatIndex = 0;
};

// Computes world-space cabin seat anchor for driver (0), front-right shotgun (1),
// rear-left (2), and rear-right (3) passengers inside a 4-seat GTA III vehicle.
inline PassengerSeatPose ComputePassengerSeatWorldPose(const Vec3 &vehPos,
                                                       const Vec3 &vehRight,
                                                       const Vec3 &vehFwd,
                                                       const Vec3 &vehUp,
                                                       uint8_t seatIndex)
{
	float localR = -0.46f;
	float localF = 0.12f;
	float localU = 0.32f;

	switch(seatIndex){
	case 0: localR = -0.46f; localF =  0.12f; localU = 0.32f; break; // Driver
	case 1: localR =  0.46f; localF =  0.12f; localU = 0.32f; break; // Front-right shotgun
	case 2: localR = -0.46f; localF = -0.68f; localU = 0.34f; break; // Rear-left
	case 3: localR =  0.46f; localF = -0.68f; localU = 0.34f; break; // Rear-right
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

// VR passengers (seat 1..3) are not holding a steering wheel and therefore retain full
// access to dual-wielding, two-handed rifles/shotguns/SMGs, and throwables out the window.
inline constexpr bool AllowsFullPassengerVrArsenal(bool isMultiplayerPassenger)
{
	return isMultiplayerPassenger;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_VR_PASSENGER_H
