#include "VrSandboxImmersion.h"

#include <cstdio>
#include <cstdlib>

using namespace VrSandboxImmersion;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

int main()
{
	const Vec3 wheel{ 0.0f, 0.5f, 1.0f };
	const Vec3 right{ 1.0f, 0.0f, 0.0f };
	const Vec3 fwd{ 0.0f, 1.0f, 0.0f };
	const Vec3 up{ 0.0f, 0.0f, 1.0f };

	// 1. Center-console physical handbrake lever + ratchet clicks + release
	{
		HandbrakeLever lever;
		const Vec3 anchor = HandbrakeLever::ComputeAnchor(wheel, right, fwd, up);
		HandState hands[2]{};
		hands[1].valid = true;
		hands[1].free = true;
		hands[1].pos = anchor;
		hands[1].grip = 0.0f;

		auto r0 = lever.Update(anchor, up, hands, true);
		check(!r0.grabbed && !r0.engaged, "handbrake idle before grip");

		// Squeeze grip at console anchor
		hands[1].grip = 0.85f;
		auto r1 = lever.Update(anchor, up, hands, true);
		check(r1.grabbed && r1.grabbedHand == 1 && !r1.engaged, "handbrake grabbed at anchor before pull");

		// Pull up 3.5 cm -> 1st ratchet click, not yet engaged
		hands[1].pos.z = anchor.z + 0.035f;
		auto r2 = lever.Update(anchor, up, hands, true);
		check(r2.ratchetClick && r2.ratchetHand == 1 && !r2.engaged, "first ratchet click on upward pull");

		// Pull up 7.5 cm -> 2nd ratchet click AND handbrake engaged
		hands[1].pos.z = anchor.z + 0.075f;
		auto r3 = lever.Update(anchor, up, hands, true);
		check(r3.ratchetClick && r3.engaged && r3.pullFraction > 0.5f, "handbrake engages with ratchet click");

		// Lower slightly to 4.5 cm (hysteresis keeps engaged above 3 cm)
		hands[1].pos.z = anchor.z + 0.045f;
		auto r4 = lever.Update(anchor, up, hands, true);
		check(r4.engaged && !r4.ratchetClick, "hysteresis holds handbrake engaged");

		// Release grip -> disengages cleanly
		hands[1].grip = 0.1f;
		auto r5 = lever.Update(anchor, up, hands, true);
		check(!r5.grabbed && !r5.engaged, "releasing grip drops handbrake");

		// Busy hand (e.g. gripping steering wheel) must never trigger handbrake
		hands[1].free = false;
		hands[1].grip = 0.9f;
		hands[1].pos = anchor;
		auto r6 = lever.Update(anchor, up, hands, true);
		check(!r6.grabbed && !r6.engaged, "non-free hand cannot grab handbrake");
	}

	// 2. Overhead emergency vehicle siren switch + cooldown debounce
	{
		OverheadSirenSwitch sw;
		const Vec3 anchor = OverheadSirenSwitch::ComputeAnchor(wheel, right, fwd, up);
		HandState hands[2]{};
		hands[0].valid = true;
		hands[0].free = true;
		hands[0].pos = anchor;
		hands[0].trigger = 0.0f;

		check(!sw.Update(anchor, hands, 1000, true).toggled, "no toggle before tap");
		hands[0].trigger = 0.8f;
		auto t1 = sw.Update(anchor, hands, 1100, true);
		check(t1.toggled && t1.triggerHand == 0, "overhead siren toggles on rising tap");

		// Holding trigger must not re-toggle
		check(!sw.Update(anchor, hands, 1200, true).toggled, "holding trigger does not re-toggle");

		// Rapid re-tap within 450 ms cooldown is debounced
		hands[0].trigger = 0.0f;
		sw.Update(anchor, hands, 1300, true);
		hands[0].trigger = 0.9f;
		check(!sw.Update(anchor, hands, 1400, true).toggled, "rapid tap inside cooldown ignored");

		// Tap after cooldown toggles again
		hands[0].trigger = 0.0f;
		sw.Update(anchor, hands, 1600, true);
		hands[0].trigger = 0.9f;
		check(sw.Update(anchor, hands, 1700, true).toggled, "tap after cooldown toggles again");
	}

	// 3. Physical car door grab-to-exit (interior) & grab-to-enter (exterior)
	{
		DoorGrabGesture door;
		const Vec3 interior = DoorGrabGesture::ComputeInteriorAnchor(wheel, right, fwd, up);
		HandState hands[2]{};
		hands[0].valid = true;
		hands[0].free = true;
		hands[0].pos = interior;
		hands[0].grip = 0.85f;

		check(!door.UpdateInteriorExit(interior, right, hands, 2000, true).triggered,
		      "interior grab arms without triggering until pulled");
		// Push/pull door outward by 11 cm (-right)
		hands[0].pos.x = interior.x - 0.11f;
		auto d1 = door.UpdateInteriorExit(interior, right, hands, 2050, true);
		check(d1.triggered && d1.hand == 0, "interior door push triggers exit");

		// Cooldown prevents accidental re-trigger
		hands[0].grip = 0.0f;
		door.UpdateInteriorExit(interior, right, hands, 2200, true);
		hands[0].pos = interior;
		hands[0].grip = 0.9f;
		door.UpdateInteriorExit(interior, right, hands, 2300, true);
		hands[0].pos.x = interior.x - 0.15f;
		check(!door.UpdateInteriorExit(interior, right, hands, 2400, true).triggered,
		      "door grab cooldown prevents double trigger");

		// Exterior on-foot door pull (away from car on passenger side)
		const Vec3 leftDoor{ -1.0f, 0.0f, 1.0f };
		const Vec3 rightDoor{ 1.0f, 0.0f, 1.0f };
		hands[0].valid = false;
		hands[1].valid = true;
		hands[1].free = true;
		hands[1].pos = rightDoor;
		hands[1].grip = 0.0f;
		door.UpdateExteriorEnter(leftDoor, rightDoor, right, hands, 4000, true);
		hands[1].grip = 0.85f;
		check(!door.UpdateExteriorEnter(leftDoor, rightDoor, right, hands, 4050, true).triggered,
		      "exterior door grab arms on grip");
		// Pulling inward toward car must NOT trigger exterior enter
		hands[1].pos.x = rightDoor.x - 0.12f;
		check(!door.UpdateExteriorEnter(leftDoor, rightDoor, right, hands, 4100, true).triggered,
		      "pushing inward toward car does not trigger exterior enter");
		// Pulling outward away from car (+right) triggers enter
		hands[1].pos.x = rightDoor.x + 0.12f;
		auto d2 = door.UpdateExteriorEnter(leftDoor, rightDoor, right, hands, 4150, true);
		check(d2.triggered && d2.hand == 1, "pulling exterior car door outward triggers enter");
	}

	std::printf("PASS test-vr-sandbox-immersion\n");
	return 0;
}
