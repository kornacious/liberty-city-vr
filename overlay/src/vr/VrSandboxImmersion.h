#pragma once
#ifndef LIBERTYVR_VR_SANDBOX_IMMERSION_H
#define LIBERTYVR_VR_SANDBOX_IMMERSION_H

#include <algorithm>
#include <cmath>
#include <cstdint>

// Interactive sandbox VR immersion gesture controllers (pure C++17, host-testable):
//   1. HandbrakeLever      — Center-console physical drift handbrake with tactile
//                            ratchet clicks on upward pull.
//   2. OverheadSirenSwitch — Overhead roof-console reach-and-tap to toggle
//                            emergency vehicle sirens & lightbars.
//   3. DoorGrabGesture     — Physical grab-and-pull on interior or parked exterior
//                            car door handles to exit/enter vehicles naturally.
namespace VrSandboxImmersion {

struct Vec3 {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
};

inline Vec3 Sub(const Vec3 &a, const Vec3 &b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 Add(const Vec3 &a, const Vec3 &b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 Scale(const Vec3 &v, float s) { return { v.x * s, v.y * s, v.z * s }; }
inline float Dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float LengthSq(const Vec3 &v) { return Dot(v, v); }
inline float Distance(const Vec3 &a, const Vec3 &b) { return std::sqrt(LengthSq(Sub(a, b))); }
inline bool IsFinite(const Vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

struct HandState {
	Vec3 pos{};
	float grip = 0.0f;
	float trigger = 0.0f;
	bool valid = false;
	bool free = false; // Not holding wheel/weapon/PDA/Radio
};

// ---------------------------------------------------------------------------
// 1. Center-console physical handbrake lever with mechanical ratchet clicks
// ---------------------------------------------------------------------------
struct HandbrakeUpdate {
	bool engaged = false;
	bool grabbed = false;
	int grabbedHand = -1;
	bool ratchetClick = false;
	int ratchetHand = -1;
	float pullFraction = 0.0f; // [0..1]
};

struct HandbrakeLever {
	static constexpr float kGrabRadius = 0.24f;
	static constexpr float kGrabGripThreshold = 0.72f;
	static constexpr float kReleaseGripThreshold = 0.45f;
	static constexpr float kEngagePullMeters = 0.06f;
	static constexpr float kDisengagePullMeters = 0.03f;
	static constexpr float kMaxPullMeters = 0.14f;
	static constexpr float kRatchetStepMeters = 0.028f;
	static constexpr int kMaxRatchetNotch = 4;

	int grabbedHand = -1;
	Vec3 grabStartPos{};
	int lastRatchetNotch = 0;
	bool engaged = false;
	bool gripWasDown[2] = { false, false };

	void Reset()
	{
		grabbedHand = -1;
		grabStartPos = {};
		lastRatchetNotch = 0;
		engaged = false;
		gripWasDown[0] = gripWasDown[1] = false;
	}

	// Computes the ergonomic center-console handbrake anchor relative to the
	// driver's steering wheel center in vehicle world space.
	static Vec3 ComputeAnchor(const Vec3 &wheelCenter, const Vec3 &right,
	                          const Vec3 &forward, const Vec3 &up)
	{
		// Inboard (+0.30m right), slightly aft (-0.14m forward), below wheel (-0.32m up).
		return Add(wheelCenter, Add(Scale(right, 0.30f),
		       Add(Scale(forward, -0.14f), Scale(up, -0.32f))));
	}

	HandbrakeUpdate Update(const Vec3 &anchor, const Vec3 &vehicleUp,
	                       const HandState hands[2], bool enabled)
	{
		HandbrakeUpdate out{};
		if(!enabled || !IsFinite(anchor) || !IsFinite(vehicleUp)){
			Reset();
			return out;
		}

		// Validate active grab
		if(grabbedHand >= 0 && grabbedHand < 2){
			const HandState &h = hands[grabbedHand];
			if(!h.valid || !h.free || h.grip < kReleaseGripThreshold || !IsFinite(h.pos)){
				grabbedHand = -1;
				engaged = false;
				lastRatchetNotch = 0;
			}
		}

		// Acquire new grab on rising grip edge inside console reach zone
		if(grabbedHand < 0){
			float bestDist = kGrabRadius;
			int bestHand = -1;
			for(int i = 0; i < 2; ++i){
				const HandState &h = hands[i];
				const bool gripDown = h.valid && h.free && h.grip >= kGrabGripThreshold;
				const bool risingEdge = gripDown && !gripWasDown[i];
				if(risingEdge && IsFinite(h.pos)){
					const float d = Distance(h.pos, anchor);
					if(d <= bestDist){
						bestDist = d;
						bestHand = i;
					}
				}
			}
			if(bestHand >= 0){
				grabbedHand = bestHand;
				grabStartPos = hands[bestHand].pos;
				lastRatchetNotch = 0;
				engaged = false;
			}
		}

		for(int i = 0; i < 2; ++i)
			gripWasDown[i] = hands[i].valid && hands[i].grip >= kGrabGripThreshold;

		if(grabbedHand >= 0){
			const float pull = std::max(0.0f, Dot(Sub(hands[grabbedHand].pos, grabStartPos), vehicleUp));
			if(!engaged && pull >= kEngagePullMeters)
				engaged = true;
			else if(engaged && pull <= kDisengagePullMeters)
				engaged = false;

			const int notch = std::min(kMaxRatchetNotch, int(pull / kRatchetStepMeters));
			if(notch > lastRatchetNotch){
				out.ratchetClick = true;
				out.ratchetHand = grabbedHand;
				lastRatchetNotch = notch;
			}else if(notch < lastRatchetNotch){
				lastRatchetNotch = notch;
			}

			out.grabbed = true;
			out.grabbedHand = grabbedHand;
			out.engaged = engaged;
			out.pullFraction = std::min(1.0f, pull / kMaxPullMeters);
		}
		return out;
	}
};

// ---------------------------------------------------------------------------
// 2. Emergency vehicle overhead siren / lightbar switch reach-and-tap
// ---------------------------------------------------------------------------
struct SirenSwitchUpdate {
	bool toggled = false;
	int triggerHand = -1;
};

struct OverheadSirenSwitch {
	static constexpr float kSwitchRadius = 0.22f;
	static constexpr float kActivateThreshold = 0.65f;
	static constexpr uint32_t kCooldownMs = 450u;

	bool activeWasDown[2] = { false, false };
	uint32_t lastToggleMs = 0;
	bool hasToggled = false;

	void Reset()
	{
		activeWasDown[0] = activeWasDown[1] = false;
		lastToggleMs = 0;
		hasToggled = false;
	}

	static Vec3 ComputeAnchor(const Vec3 &wheelCenter, const Vec3 &right,
	                          const Vec3 &forward, const Vec3 &up)
	{
		// Centered overhead mirror/lightbar console (+0.20m inboard, +0.06m fwd, +0.36m up).
		return Add(wheelCenter, Add(Scale(right, 0.20f),
		       Add(Scale(forward, 0.06f), Scale(up, 0.36f))));
	}

	SirenSwitchUpdate Update(const Vec3 &anchor, const HandState hands[2],
	                         uint32_t nowMs, bool enabled)
	{
		SirenSwitchUpdate out{};
		if(!enabled || !IsFinite(anchor)){
			activeWasDown[0] = activeWasDown[1] = false;
			return out;
		}
		const bool cooledDown = !hasToggled || (nowMs - lastToggleMs >= kCooldownMs);
		for(int i = 0; i < 2; ++i){
			const HandState &h = hands[i];
			const bool pressed = h.valid && h.free &&
				(h.trigger >= kActivateThreshold || h.grip >= 0.72f);
			const bool rising = pressed && !activeWasDown[i];
			activeWasDown[i] = pressed;
			if(rising && cooledDown && !out.toggled && IsFinite(h.pos)){
				if(Distance(h.pos, anchor) <= kSwitchRadius){
					out.toggled = true;
					out.triggerHand = i;
					lastToggleMs = nowMs;
					hasToggled = true;
				}
			}
		}
		return out;
	}
};

// ---------------------------------------------------------------------------
// 3. Physical vehicle door handle grab-to-enter (on foot) & grab-to-exit (in car)
// ---------------------------------------------------------------------------
struct DoorGrabUpdate {
	bool triggered = false;
	bool armed = false;
	bool justArmed = false;
	int hand = -1;
	int armedHand = -1;
	float pullFraction = 0.0f;
};

struct DoorGrabGesture {
	static constexpr float kInteriorGrabRadius = 0.22f;
	static constexpr float kExteriorGrabRadius = 0.44f;
	static constexpr float kGripThreshold = 0.75f;
	static constexpr float kReleaseThreshold = 0.45f;
	static constexpr float kPullTriggerMeters = 0.09f;
	static constexpr uint32_t kCooldownMs = 1500u;

	int armedHand = -1;
	Vec3 grabStartPos{};
	Vec3 pullDir{}; // Unit-ish outward direction for pull check
	uint32_t lastTriggerMs = 0;
	bool hasTriggered = false;
	bool gripWasDown[2] = { false, false };

	void Reset(uint32_t cooldownStartMs = 0)
	{
		armedHand = -1;
		grabStartPos = {};
		pullDir = {};
		gripWasDown[0] = gripWasDown[1] = false;
		if(cooldownStartMs != 0){
			lastTriggerMs = cooldownStartMs;
			hasTriggered = true;
		}
	}

	// Interior driver-side door handle anchor relative to steering wheel center.
	static Vec3 ComputeInteriorAnchor(const Vec3 &wheelCenter, const Vec3 &right,
	                                  const Vec3 &forward, const Vec3 &up)
	{
		return Add(wheelCenter, Add(Scale(right, -0.36f),
		       Add(Scale(forward, -0.08f), Scale(up, -0.18f))));
	}

	// Interior exit: grab near driver door handle + push outward (-right) or pull >= 9 cm.
	DoorGrabUpdate UpdateInteriorExit(const Vec3 &doorAnchor, const Vec3 &vehicleRight,
	                                  const HandState hands[2], uint32_t nowMs, bool enabled)
	{
		return UpdateCommon(doorAnchor, Scale(vehicleRight, -1.0f),
			kInteriorGrabRadius, hands, nowMs, enabled, /*allowBidirectional=*/true);
	}

	// Exterior enter: grab near nearest left/right car door handle + pull >= 9 cm away from car.
	DoorGrabUpdate UpdateExteriorEnter(const Vec3 &leftDoor, const Vec3 &rightDoor,
	                                   const Vec3 &vehicleRight,
	                                   const HandState hands[2], uint32_t nowMs, bool enabled)
	{
		DoorGrabUpdate out{};
		if(!enabled || !IsFinite(leftDoor) || !IsFinite(rightDoor)){
			armedHand = -1;
			gripWasDown[0] = gripWasDown[1] = false;
			return out;
		}
		// Pick whichever door is closer to any free hand.
		float bestL = 1000.0f, bestR = 1000.0f;
		for(int i = 0; i < 2; ++i){
			if(hands[i].valid && hands[i].free && IsFinite(hands[i].pos)){
				bestL = std::min(bestL, Distance(hands[i].pos, leftDoor));
				bestR = std::min(bestR, Distance(hands[i].pos, rightDoor));
			}
		}
		if(bestL <= bestR)
			return UpdateCommon(leftDoor, Scale(vehicleRight, -1.0f), kExteriorGrabRadius, hands, nowMs, enabled, false);
		return UpdateCommon(rightDoor, vehicleRight, kExteriorGrabRadius, hands, nowMs, enabled, false);
	}

private:
	DoorGrabUpdate UpdateCommon(const Vec3 &anchor, const Vec3 &outwardDir,
	                            float radius, const HandState hands[2],
	                            uint32_t nowMs, bool enabled, bool allowBidirectional)
	{
		DoorGrabUpdate out{};
		if(!enabled || !IsFinite(anchor) || !IsFinite(outwardDir)){
			armedHand = -1;
			gripWasDown[0] = gripWasDown[1] = false;
			return out;
		}
		const bool cooledDown = !hasTriggered || (nowMs - lastTriggerMs >= kCooldownMs);
		if(!cooledDown){
			armedHand = -1;
			for(int i = 0; i < 2; ++i)
				gripWasDown[i] = hands[i].valid && hands[i].grip >= kGripThreshold;
			return out;
		}

		if(armedHand >= 0 && armedHand < 2){
			const HandState &h = hands[armedHand];
			if(!h.valid || !h.free || h.grip < kReleaseThreshold || !IsFinite(h.pos))
				armedHand = -1;
		}

		if(armedHand < 0){
			float bestDist = radius;
			int bestHand = -1;
			for(int i = 0; i < 2; ++i){
				const HandState &h = hands[i];
				const bool down = h.valid && h.free && h.grip >= kGripThreshold;
				const bool rising = down && !gripWasDown[i];
				if(rising && IsFinite(h.pos)){
					const float d = Distance(h.pos, anchor);
					if(d <= bestDist){
						bestDist = d;
						bestHand = i;
					}
				}
			}
			if(bestHand >= 0){
				armedHand = bestHand;
				grabStartPos = hands[bestHand].pos;
				pullDir = outwardDir;
				out.justArmed = true;
			}
		}

		for(int i = 0; i < 2; ++i)
			gripWasDown[i] = hands[i].valid && hands[i].grip >= kGripThreshold;

		if(armedHand >= 0){
			const Vec3 delta = Sub(hands[armedHand].pos, grabStartPos);
			const float proj = Dot(delta, pullDir);
			const float displacement = allowBidirectional ? std::fabs(proj) : std::max(0.0f, proj);
			out.armed = true;
			out.armedHand = armedHand;
			out.pullFraction = std::min(1.0f, displacement / kPullTriggerMeters);
			if(displacement >= kPullTriggerMeters){
				out.triggered = true;
				out.hand = armedHand;
				out.armed = false;
				out.armedHand = -1;
				armedHand = -1;
				lastTriggerMs = nowMs;
				hasTriggered = true;
			}
		}
		return out;
	}
};

} // namespace VrSandboxImmersion

#endif
