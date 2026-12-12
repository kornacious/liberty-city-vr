#include "VrComfortVignette.h"
#include "VrAimSmoothing.h"
#include "VrDrivingPhysics.h"
#include "AutosaveTransaction.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

bool
Near(float a, float b, float eps = 1e-3f)
{
	return std::fabs(a - b) <= eps;
}

void
TestComfortVignette()
{
	// Disabled or 0% strength -> always 0.
	assert(VrComfortVignette::ComputeTarget(false, 65, 1.0f, 1.0f, 1.0f, false) == 0.0f);
	assert(VrComfortVignette::ComputeTarget(true, 0, 1.0f, 1.0f, 1.0f, false) == 0.0f);

	// Stationary on foot -> 0.
	assert(VrComfortVignette::ComputeTarget(true, 65, 0.05f, 0.02f, 0.0f, false) == 0.0f);

	// Smooth turn drives stronger vignette than straight walking.
	const float walkOnly = VrComfortVignette::ComputeTarget(true, 60, 1.0f, 0.0f, 0.0f, false);
	const float turnFull = VrComfortVignette::ComputeTarget(true, 60, 0.0f, 1.0f, 0.0f, false);
	assert(walkOnly > 0.3f && walkOnly < turnFull);
	assert(Near(turnFull, 0.60f));

	// Vehicle straight driving (low lateral accel) -> 0; hard cornering -> strong.
	assert(VrComfortVignette::ComputeTarget(true, 50, 0.0f, 0.0f, 0.10f, true) == 0.0f);
	const float corner = VrComfortVignette::ComputeTarget(true, 50, 0.0f, 0.0f, 1.0f, true);
	assert(Near(corner, 0.50f));

	// Asymmetric smoothing: ramp-in is strictly faster than fade-out.
	const float rampIn = VrComfortVignette::SmoothStep(0.0f, 1.0f, 0.05f);
	const float fadeOut = 1.0f - VrComfortVignette::SmoothStep(1.0f, 0.0f, 0.05f);
	assert(rampIn > fadeOut);
}

void
TestAimSmoothingAndVirtualStock()
{
	// One-Euro filter damps small high-frequency tremor while tracking large flicks quickly.
	VrAimSmoothing::OneEuroDirectionFilter filter;
	const VrAimSmoothing::Vec3 base = { 0.0f, 1.0f, 0.0f };
	filter.Filter(base, 0.011f, 1.2f, 14.0f);
	const VrAimSmoothing::Vec3 jitter = { 0.015f, 1.0f, 0.0f };
	const VrAimSmoothing::Vec3 damped = filter.Filter(jitter, 0.011f, 1.2f, 14.0f);
	assert(damped.x > 0.0f && damped.x < 0.008f); // Tremor heavily damped

	// Large rapid flick passes through much more strongly.
	const VrAimSmoothing::Vec3 flick = { 0.7f, 0.7f, 0.0f };
	const VrAimSmoothing::Vec3 tracked = filter.Filter(flick, 0.011f, 1.2f, 14.0f);
	assert(tracked.x > 0.35f);

	// Virtual stock engages when trigger hand is near shoulder, not when hip-firing far away.
	const VrAimSmoothing::Vec3 shoulder = { 0.14f, -0.04f, 1.44f };
	const VrAimSmoothing::Vec3 supportNear = { 0.14f, 0.55f, 1.44f };
	const VrAimSmoothing::Vec3 trigNear = { 0.14f, 0.12f, 1.44f };
	const VrAimSmoothing::Vec3 shakyAim = VrAimSmoothing::Normalize({ 0.18f, 0.98f, 0.0f });
	const VrAimSmoothing::Vec3 stocked = VrAimSmoothing::ApplyVirtualStock(
		shakyAim, trigNear, supportNear, shoulder);
	assert(stocked.x < shakyAim.x && stocked.x > 0.05f);

	const VrAimSmoothing::Vec3 trigFar = { 0.14f, 0.50f, 0.95f };
	const VrAimSmoothing::Vec3 hipFire = VrAimSmoothing::ApplyVirtualStock(
		shakyAim, trigFar, supportNear, shoulder);
	assert(Near(hipFire.x, shakyAim.x));
}

void
TestPhysicsThrowingAndRecoil()
{
	// Stationary trigger release falls back to baseline speed along aim direction.
	const VrAimSmoothing::Vec3 aim = { 0.0f, 1.0f, 0.0f };
	const VrAimSmoothing::Vec3 stationary = VrAimSmoothing::ComputeThrowLaunchVelocity(
		aim, { 0.0f, 0.0f, 0.0f }, 0.46f);
	assert(Near(VrAimSmoothing::Length(stationary), 0.46f));

	// Soft toss < hard throw.
	const VrAimSmoothing::Vec3 softToss = VrAimSmoothing::ComputeThrowLaunchVelocity(
		aim, { 0.0f, 1.0f, 0.3f }, 0.46f);
	const VrAimSmoothing::Vec3 hardThrow = VrAimSmoothing::ComputeThrowLaunchVelocity(
		aim, { 0.0f, 5.5f, 1.5f }, 0.46f);
	assert(VrAimSmoothing::Length(softToss) < 0.40f);
	assert(VrAimSmoothing::Length(hardThrow) > 0.70f);
	assert(VrAimSmoothing::Length(hardThrow) <= 0.881f);

	// Recoil spring kicks and decays monotonically; two-handed reduces kick.
	VrAimSmoothing::RecoilKickSpring s1, s2;
	s1.Trigger(0.020f, 0.07f, false);
	s2.Trigger(0.020f, 0.07f, true);
	assert(s2.backMeters < s1.backMeters);
	assert(s2.pitchRad < s1.pitchRad);
	const float initial = s1.backMeters;
	s1.Step(0.05f);
	assert(s1.backMeters > 0.0f && s1.backMeters < initial);
	for(int i = 0; i < 40; ++i) s1.Step(0.05f);
	assert(s1.backMeters == 0.0f && s1.pitchRad == 0.0f);
}

void
TestDrivingPhysicsAndPhysicalCrouch()
{
	const float maxAngle = 1.3962634f;
	// Smooth steering self-centering: returns toward 0, faster when moving fast.
	const float stoppedNext = VrDrivingPhysics::StepSteeringSelfCenter(1.0f, maxAngle, 0.0f, 0.05f);
	const float fastNext = VrDrivingPhysics::StepSteeringSelfCenter(1.0f, maxAngle, 0.55f, 0.05f);
	assert(stoppedNext > 0.0f && stoppedNext < 1.0f);
	assert(fastNext > 0.0f && fastNext < stoppedNext);
	assert(VrDrivingPhysics::StepSteeringSelfCenter(0.004f, maxAngle, 0.5f, 0.05f) == 0.0f);

	// Dodo yoke pitch deadzone and symmetry.
	assert(VrDrivingPhysics::ComputeDodoYokePitch(0.01f) == 0.0f);
	assert(Near(VrDrivingPhysics::ComputeDodoYokePitch(0.16f), 1.0f));
	assert(Near(VrDrivingPhysics::ComputeDodoYokePitch(-0.16f), -1.0f));

	// Physical crouch detector with 10 cm hysteresis band.
	VrDrivingPhysics::PhysicalCrouchDetector det;
	assert(!det.Update(0.0f, true, false, false));   // Standing baseline = 0.0
	assert(!det.Update(-0.20f, true, false, false)); // Slight slouch (< 0.32m) -> still standing
	assert(det.Update(-0.35f, true, false, false));  // Duck >= 0.32m -> crouched!
	assert(det.Update(-0.26f, true, false, false));  // Hysteresis band (still > 0.22m drop) -> stays crouched!
	assert(!det.Update(-0.18f, true, false, false)); // Risen above -0.22m -> stands up!
	// Disabled in seated mode or vehicles.
	assert(!det.Update(-0.50f, true, true, false));
	assert(!det.Update(-0.50f, true, false, true));
}

struct MockLongPathOps {
	std::string lastTmp, lastBak, lastDest;
	bool Write(const char *p) { lastTmp = p; return true; }
	bool Exists(const char *) { return true; }
	bool Validate(const char *) { return true; }
	bool Sync(const char *) { return true; }
	bool Copy(const char *, const char *) { return true; }
	bool Replace(const char *src, const char *dst) {
		if(std::string(dst).find(".bak") != std::string::npos) lastBak = dst;
		else lastDest = dst;
		(void)src;
		return true;
	}
	bool SyncDirectory(const char *) { return true; }
	void Remove(const char *) {}
};

void
TestAutosaveLongWindowsPath()
{
	// Previously failed silently because 259-char path + ".bak.tmp" (8 bytes) overflowed 260-byte buffers.
	std::string longDir(245, 'a');
	std::string longSave = "C:\\" + longDir + "\\GTA3sf1.b";
	assert(longSave.size() == 258);
	MockLongPathOps ops;
	assert(AutosaveTransaction::Save(ops, longSave.c_str()));
	assert(ops.lastTmp == longSave + ".tmp");
	assert(ops.lastBak == longSave + ".bak");
	assert(ops.lastDest == longSave);
}

} // namespace

int
main()
{
	TestComfortVignette();
	TestAimSmoothingAndVirtualStock();
	TestPhysicsThrowingAndRecoil();
	TestDrivingPhysicsAndPhysicalCrouch();
	TestAutosaveLongWindowsPath();
	std::printf("test-vr-gameplay-polish: all assertions passed\n");
	return 0;
}
