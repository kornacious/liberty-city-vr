#include "VrDamagedHood.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {

int gChecks = 0;

void Check(bool ok, const char *msg)
{
	++gChecks;
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

void TestModeMetadataAndCycling()
{
	Check(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY == 0,
		"default mode is Cracked Latch + Breakaway");
	Check(VrDamagedHood::ClampMode(-5) == VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY,
		"negative INI value falls back to default mode");
	Check(VrDamagedHood::ClampMode(99) == VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY,
		"out-of-range INI value falls back to default mode");
	for(int mode = 0; mode < VrDamagedHood::MODE_COUNT; ++mode)
		Check(VrDamagedHood::ClampMode(mode) == mode, "valid mode clamps to itself");

	Check(std::strcmp(VrDamagedHood::GetModeName(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY),
		"CRACKED LATCH + BREAKAWAY") == 0, "default mode display name matches");
	Check(std::strcmp(VrDamagedHood::GetModeName(VrDamagedHood::MODE_INSTANT_BREAKAWAY),
		"INSTANT BREAKAWAY") == 0, "instant breakaway display name matches");
	Check(std::strcmp(VrDamagedHood::GetModeName(VrDamagedHood::MODE_VANILLA),
		"VANILLA") == 0, "vanilla display name matches");

	Check(VrDamagedHood::CycleMode(0, +1) == 1, "forward cycle 0 -> 1");
	Check(VrDamagedHood::CycleMode(1, +1) == 2, "forward cycle 1 -> 2");
	Check(VrDamagedHood::CycleMode(2, +1) == 0, "forward cycle wraps 2 -> 0");
	Check(VrDamagedHood::CycleMode(0, -1) == 2, "reverse cycle wraps 0 -> 2");
	Check(VrDamagedHood::CycleMode(2, -1) == 1, "reverse cycle 2 -> 1");
	Check(VrDamagedHood::CycleMode(1, -1) == 0, "reverse cycle 1 -> 0");
}

void TestDetachPolicy()
{
	Check(VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_INSTANT_BREAKAWAY, 0.0f),
		"instant breakaway detaches while stationary");
	Check(VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_INSTANT_BREAKAWAY, -0.5f),
		"instant breakaway detaches in reverse");
	Check(!VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_VANILLA, 0.0f),
		"vanilla never auto-detaches when stopped");
	Check(!VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_VANILLA, 1.5f),
		"vanilla never auto-detaches at high speed");

	Check(!VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY, 0.0f),
		"cracked latch stays attached when stationary");
	Check(!VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY, 0.29f),
		"cracked latch stays attached below breakaway speed");
	Check(!VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY, -0.45f),
		"cracked latch does not detach in reverse");
	Check(VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY, 0.30f),
		"cracked latch detaches at breakaway threshold");
	Check(VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY, 0.65f),
		"cracked latch detaches at high forward speed");
	Check(!VrDamagedHood::ShouldDetachAtSpeed(VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY,
		std::numeric_limits<float>::quiet_NaN()),
		"NaN speed never triggers detachment");
}

void TestStandardBonnetClampAndIdempotence()
{
	constexpr float kVanillaOpen = 0.9424778f; // PI * 0.3f (~54 deg)
	Check(!VrDamagedHood::IsReverseHinged(0.0f, kVanillaOpen), "standard bonnet is not reverse-hinged");

	// High open angle (e.g. stolen car or switched live from Vanilla) clamps immediately.
	float angle = 0.85f;
	float vel = 0.20f;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, kVanillaOpen);
	Check(std::fabs(angle - VrDamagedHood::kCrackedMaxAngleRad) < 1e-6f,
		"standard bonnet upper clamp caps at cracked-latch maximum");
	Check(vel < 0.0f && std::fabs(vel - 0.20f * VrDamagedHood::kLatchStopBounce) < 1e-6f,
		"hitting upper stop applies damped metallic bounce");

	// Second call in the same frame (second stereo eye / mirror pass) is strictly idempotent.
	const float angleAfterFirst = angle;
	const float velAfterFirst = vel;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, kVanillaOpen);
	Check(angle == angleAfterFirst && vel == velAfterFirst,
		"clamping at upper stop is idempotent across multiple render passes");

	// Closed angle lifts to the visible cracked resting gap.
	angle = 0.0f;
	vel = -0.10f;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, kVanillaOpen);
	Check(std::fabs(angle - VrDamagedHood::kCrackedMinAngleRad) < 1e-6f,
		"standard bonnet lower clamp maintains cracked resting gap");
	Check(vel > 0.0f && std::fabs(vel - (-0.10f * VrDamagedHood::kLatchStopBounce)) < 1e-6f,
		"hitting lower stop applies damped metallic bounce");

	// Second call at lower stop is also idempotent.
	const float loAngle = angle;
	const float loVel = vel;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, kVanillaOpen);
	Check(angle == loAngle && vel == loVel,
		"clamping at lower stop is idempotent across multiple render passes");

	// Interior angle stays untouched.
	angle = 0.11f;
	vel = 0.03f;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, kVanillaOpen);
	Check(angle == 0.11f && vel == 0.03f,
		"angle inside cracked-latch band rattles freely without interference");
}

void TestReverseBonnetClampAndAirflow()
{
	constexpr float kRevOpen = -0.9424778f; // HANDLING_REV_BONNET (-54 deg)
	Check(VrDamagedHood::IsReverseHinged(kRevOpen, 0.0f), "reverse-hinged bonnet detected");

	float angle = -0.75f;
	float vel = -0.15f;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, kRevOpen, 0.0f);
	Check(std::fabs(angle - (-VrDamagedHood::kRevCrackedMaxAngleRad)) < 1e-6f,
		"reverse bonnet clamps to tighter negative maximum");
	Check(vel > 0.0f, "reverse bonnet upper-opening stop bounces back toward latch");

	angle = 0.0f;
	vel = 0.08f;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, kRevOpen, 0.0f);
	Check(std::fabs(angle - (-VrDamagedHood::kRevCrackedMinAngleRad)) < 1e-6f,
		"reverse bonnet maintains negative cracked resting gap");
	Check(vel < 0.0f, "reverse bonnet lower stop bounces gently");

	// Airflow tick lifts standard bonnet upward (positive) and reverse bonnet toward negative open.
	float stdAngle = VrDamagedHood::kCrackedMinAngleRad;
	float stdVel = 0.0f;
	VrDamagedHood::ApplyCrackedLatchAirflowTick(stdAngle, stdVel, 0.0f, 0.9424778f, 0.25f, 1.0f / 60.0f);
	Check(stdVel > 0.0f, "moderate forward speed adds positive airflow lift on standard bonnet");

	float revAngle = -VrDamagedHood::kRevCrackedMinAngleRad;
	float revVel = 0.0f;
	VrDamagedHood::ApplyCrackedLatchAirflowTick(revAngle, revVel, kRevOpen, 0.0f, 0.25f, 1.0f / 60.0f);
	Check(revVel < 0.0f, "moderate forward speed adds negative airflow lift on reverse bonnet");

	// Below airflow threshold, no lift bias is added.
	float idleVel = 0.0f;
	VrDamagedHood::ApplyCrackedLatchAirflowTick(stdAngle, idleVel, 0.0f, 0.9424778f, 0.05f, 1.0f / 60.0f);
	Check(idleVel == 0.0f, "very low speed adds no airflow lift bias");
}

void TestNarrowAuthoredDoorAndSanitization()
{
	// Respect narrower authored limit if a vehicle opens less than our cap.
	float angle = 0.15f;
	float vel = 0.05f;
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, 0.10f);
	Check(std::fabs(angle - 0.10f) < 1e-6f, "never exceeds narrower authored max opening");

	// Non-finite state recovers safely into valid range.
	angle = std::numeric_limits<float>::quiet_NaN();
	vel = std::numeric_limits<float>::infinity();
	VrDamagedHood::ClampCrackedLatchDoor(angle, vel, 0.0f, 0.9424778f);
	Check(std::isfinite(angle) && std::isfinite(vel), "non-finite door state is sanitized");
}

} // namespace

int main()
{
	TestModeMetadataAndCycling();
	TestDetachPolicy();
	TestStandardBonnetClampAndIdempotence();
	TestReverseBonnetClampAndAirflow();
	TestNarrowAuthoredDoorAndSanitization();
	std::printf("Damaged hood policy: %d checks passed.\n", gChecks);
	return 0;
}
