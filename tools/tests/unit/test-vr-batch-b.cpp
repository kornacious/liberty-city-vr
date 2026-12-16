#include "VrWeaponReload.h"
#include "VrDrivingPhysics.h"
#include "Speedometer.h"
#include "VrWorldInteraction.h"
#include "QuestMovementDirection.h"
#include "VrTeleportLocomotion.h"
#include "QuestPagerInbox.h"
#include "VrOnboarding.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

int main()
{
	// 1. Full-arsenal manual reload classification, specs & Stage-2 action tracker
	{
		using namespace VrWeaponReload;
		check(IsManualReloadWeapon(kWeaponColt45, false), "Colt45 on foot");
		check(IsManualReloadWeapon(kWeaponUzi, false), "Uzi on foot");
		check(IsManualReloadWeapon(kWeaponShotgun, false), "Shotgun on foot");
		check(IsManualReloadWeapon(kWeaponAk47, false), "AK47 on foot");
		check(IsManualReloadWeapon(kWeaponM16, false), "M16 on foot");
		check(IsManualReloadWeapon(kWeaponSniperRifle, false), "Sniper on foot");
		check(IsManualReloadWeapon(kWeaponRocketLauncher, false), "Rocket on foot");
		check(!IsManualReloadWeapon(1, false), "Baseball bat not manual reload");
		check(IsManualReloadWeapon(kWeaponColt45, true), "Colt45 allowed in vehicle");
		check(IsManualReloadWeapon(kWeaponUzi, true), "Uzi allowed in vehicle");
		check(!IsManualReloadWeapon(kWeaponAk47, true), "Rifle excluded in vehicle");
		check(!RequiresActionCycle(kWeaponColt45), "Pistol no action cycle");
		check(RequiresActionCycle(kWeaponShotgun), "Shotgun requires pump");
		check(RequiresActionCycle(kWeaponAk47), "AK47 requires charging handle");
		check(RequiresActionCycle(kWeaponSniperRifle), "Sniper requires bolt");
		check(GetMagazineVisualSpec(kWeaponAk47, true).shape == SHAPE_CURVED_MAG, "AK curved mag");
		check(GetMagazineVisualSpec(kWeaponShotgun, false).shape == SHAPE_SHOTGUN_SHELL, "Shotgun shell");
		check(GetMagazineVisualSpec(kWeaponRocketLauncher, false).shape == SHAPE_ROCKET_WARHEAD, "RPG warhead");

		ActionCycleTracker tracker;
		check(!tracker.Update(true, 0.30f, 0.055f), "initial grab arms tracker");
		check(!tracker.Update(true, 0.32f, 0.055f), "forward overshoot advances start");
		check(!tracker.Update(true, 0.28f, 0.055f), "partial pull not yet complete");
		check(tracker.Update(true, 0.26f, 0.055f), "pulling >= 5.5cm completes cycle");
		check(!tracker.Update(true, std::numeric_limits<float>::quiet_NaN(), 0.055f), "NaN safe");
	}

	// 2. Turret VR aiming math & shortest-arc angle slew
	{
		using namespace VrDrivingPhysics;
		float yaw = 0.0f, pitch = 0.0f;
		check(ComputeTurretAimAngles(0.0f, 1.0f, 0.0f, yaw, pitch), "forward aim valid");
		check(std::fabs(yaw) < 1e-4f && std::fabs(pitch) < 1e-4f, "forward yields 0,0");
		check(ComputeTurretAimAngles(1.0f, 0.0f, 0.0f, yaw, pitch), "right aim valid");
		check(std::fabs(yaw - 1.5707963f) < 1e-3f, "right yields +pi/2");
		check(!ComputeTurretAimAngles(0.0f, 0.0f, 0.0f, yaw, pitch), "zero dir rejected");
		const float slewed = SlewAngleShortest(3.0f, -3.0f, 0.1f);
		check(slewed > 3.0f && slewed < 3.15f, "shortest arc wraps across +/-pi");
		check(std::fabs(SlewAngleShortest(3.0f, -3.0f, 0.5f) - (-3.0f)) < 1e-5f,
		      "snaps to target when within maxStep");
	}

	// 3. Dodo cockpit flight cluster mesh generation
	{
		Speedometer::Mesh mesh;
		Speedometer::buildFlightCluster(mesh, 85.0f, 120.0f, 0.15f, -0.25f);
		check(mesh.vertices.size() > 300u && (mesh.vertices.size() % 3u) == 0u,
		      "flight cluster generates triangle mesh");
		for(const auto &v : mesh.vertices){
			check(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z),
			      "flight cluster vertices finite");
		}
	}

	// 4. Dropped weapon bounce, melee surface haptics, shove & pickup grab
	{
		using namespace VrWorldInteraction;
		const auto wallHit = ResolveDroppedWeaponImpact(
			{ 1.0f, 2.0f, 1.5f }, { 1.0f, 0.0f, 0.0f }, { -4.0f, 1.0f, 0.0f }, 5.0f);
		check(wallHit.velocity.x > 0.0f && !wallHit.resting, "wall hit rebounds without resting");
		const auto floorRest = ResolveDroppedWeaponImpact(
			{ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.1f, 0.0f, -0.5f }, 1.0f);
		check(floorRest.resting && floorRest.velocity.z == 0.0f, "slow floor hit settles to rest");
		check(ShouldThrowStunPed(3.5f) && !ShouldThrowStunPed(1.2f), "throw stun speed threshold");
		check(ComputeMeleeSurfaceHapticScale(4.5f) > ComputeMeleeSurfaceHapticScale(1.5f),
		      "melee surface haptic scales with speed");
		check(ShouldTriggerHandShove(3.8f, 0.30f, 0.14f) &&
		      !ShouldTriggerHandShove(2.5f, 0.30f, 0.14f) &&
		      !ShouldTriggerHandShove(3.8f, 0.30f, 0.04f),
		      "single-hand shove rejects light taps and short flicks");
		check(ShouldTriggerTwoHandShove(2.1f, 2.0f, 0.40f, 0.42f, 0.16f) &&
		      !ShouldTriggerTwoHandShove(1.0f, 2.5f, 0.40f, 0.42f, 0.16f) &&
		      !ShouldTriggerTwoHandShove(2.1f, 2.0f, 0.40f, 0.42f, 0.05f),
		      "two-hand shove requires both hands pushing with follow-through");
		check(ShouldPickupHandGrab(true, 0.30f) && !ShouldPickupHandGrab(false, 0.30f),
		      "pickup hand grab threshold");
	}

	// 5. Hand-oriented movement yaw extraction & teleport arc math
	{
		const float idQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		check(std::fabs(QuestMovementDirection::PlaySpaceYawFromQuaternion(idQ)) < 1e-4f,
		      "identity quat yaw is 0");
		const float left90[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
		check(std::fabs(QuestMovementDirection::PlaySpaceYawFromQuaternion(left90) - 1.5707963f) < 1e-3f,
		      "+90 deg CCW yaw extracted");

		const auto p0 = VrTeleportLocomotion::ComputeArcPoint({ 0, 0, 1 }, { 0, 1, 0 }, 0.0f);
		const auto p1 = VrTeleportLocomotion::ComputeArcPoint({ 0, 0, 1 }, { 0, 1, 0 }, 0.5f);
		check(p1.y > p0.y && p1.z < p0.z, "teleport arc advances forward and drops under gravity");
		check(VrTeleportLocomotion::IsWalkableSurfaceNormal(0.9f), "flat floor walkable");
		check(!VrTeleportLocomotion::IsWalkableSurfaceNormal(0.2f), "steep wall rejected");
		check(VrTeleportLocomotion::IsWithinTeleportRange({ 0, 0, 0 }, { 5, 0, 0.5f }), "in range");
		check(!VrTeleportLocomotion::IsWithinTeleportRange({ 0, 0, 0 }, { 25, 0, 0 }), "too far rejected");
	}

	// 6. GTA III Pager Inbox ring buffer & Latin-1 folding
	{
		QuestPagerInbox::Inbox inbox;
		const uint16_t wideMsg[] = { '~', 'g', '~', 'C', 'a', 'f', 0x00E9u, '!', 0 };
		check(QuestPagerInbox::FoldWidePagerString(wideMsg) == "Cafe!", "strips color codes and folds Latin-1");
		inbox.Push("FIRST ALERT", 14, 5);
		inbox.Push("FIRST ALERT", 14, 5); // dedup consecutive
		check(inbox.Count() == 1u && inbox.UnreadCount() == 1, "dedupes identical consecutive alert");
		for(int i = 0; i < 20; ++i)
			inbox.Push("MSG " + std::to_string(i), i, i);
		check(inbox.Count() == QuestPagerInbox::Inbox::kMaxEntries, "capped at 16 entries");
		check(inbox.GetNewestFirst(0)->text == "MSG 19", "newest-first ordering");
		inbox.MarkAllRead();
		check(inbox.UnreadCount() == 0, "MarkAllRead clears badge");
		check(QuestPagerInbox::FormatTimestamp(9, 7) == "09:07", "formats clock timestamp");
	}

	// 7. Interactive 4-step VR Onboarding progression
	{
		VrOnboarding::Progress ob;
		ob.Start();
		check(ob.active && !ob.completed && ob.currentStep == 0, "onboarding starts at step 0");
		check(std::strlen(ob.CurrentPrompt()) > 10u, "step 0 prompt present");
		check(!ob.Update(false, false, false, false), "no advance without action");
		check(ob.Update(true, false, false, false) && ob.currentStep == 1, "step 0 -> 1 on draw");
		check(ob.Update(true, true, false, false) && ob.currentStep == 2, "step 1 -> 2 on aim/fire");
		check(ob.Update(true, true, true, false) && ob.currentStep == 3, "step 2 -> 3 on PDA");
		check(ob.Update(true, true, true, true) && ob.completed && !ob.active, "step 3 completes");
		check(ob.CompletedCount() == 4, "all 4 steps marked done");
	}

	std::printf("PASS test-vr-batch-b\n");
	return 0;
}
