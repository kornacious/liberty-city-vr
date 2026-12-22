#include "NetQuantize.h"
#include "NetAoiRelevancy.h"
#include "NetMultiAnchor.h"
#include "NetProjectileSync.h"
#include "NetStudioConfig.h"
#include "NetVrPassenger.h"
#include "NetVrRigCodec.h"

#include <cassert>
#include <cmath>
#include <cstdio>

using namespace lcvr::net;

namespace {

Quat AxisAngleQuat(float ax, float ay, float az, float angleRad)
{
	const float len = std::sqrt(ax * ax + ay * ay + az * az);
	const float half = angleRad * 0.5f;
	const float s = std::sin(half) / len;
	return NormalizeQuat({ ax * s, ay * s, az * s, std::cos(half) });
}

void TestQuaternionSmallestThreeAccuracy()
{
	const Quat samples[] = {
		{ 0.0f, 0.0f, 0.0f, 1.0f },
		AxisAngleQuat(1.0f, 0.0f, 0.0f, 0.73f),
		AxisAngleQuat(0.0f, 1.0f, 0.0f, 1.92f),
		AxisAngleQuat(0.0f, 0.0f, 1.0f, -2.41f),
		AxisAngleQuat(1.0f, 2.0f, -3.0f, 1.17f),
		AxisAngleQuat(-2.0f, 0.5f, 1.5f, 3.05f),
		{ -0.5f, -0.5f, -0.5f, -0.5f }
	};

	float worstErrDeg = 0.0f;
	for(const Quat &q : samples){
		const uint32_t packed = PackQuatSmallestThree(q);
		const Quat unpacked = UnpackQuatSmallestThree(packed);
		const float err = QuatAngularErrorDegrees(q, unpacked);
		if(err > worstErrDeg) worstErrDeg = err;
		assert(err < 0.15f);
	}
	std::printf("  quaternion smallest-three max error: %.4f deg (PASS)\n", worstErrDeg);
}

void TestWireSizesAndRoundTrip()
{
	NetVrRigSnapshot rig{};
	rig.playerId = 3;
	rig.tickSeq = 4201;
	rig.rootPos = { 942.3f, -431.8f, 16.4f };
	rig.velocity = { 4.5f, -2.1f, 0.25f };
	rig.bodyYawRad = 1.85f;
	rig.crouchFraction = 0.65f;
	rig.postureFlags = VR_POSTURE_GROUNDED | VR_POSTURE_ALIVE | VR_POSTURE_DUAL_WIELD | VR_POSTURE_LASER_ON;
	rig.headLocalOffset = { 0.25f, -0.15f, -0.12f };
	rig.headRot = AxisAngleQuat(0.2f, 0.9f, -0.3f, 0.88f);
	rig.leftHand = {
		{ -0.34f, 0.42f, 1.18f },
		AxisAngleQuat(1.0f, -0.4f, 0.2f, 1.25f),
		0.85f, 0.20f, VrHandPropKind::Weapon, 4, 3
	};
	rig.rightHand = {
		{ 0.36f, 0.55f, 1.22f },
		AxisAngleQuat(-0.3f, 1.0f, 0.5f, 0.64f),
		0.95f, 0.90f, VrHandPropKind::Weapon, 2, 5
	};
	rig.vehicleNetId = 17;
	rig.vehicleSeat = 1; // Passenger seat
	rig.inVehicle = true;
	rig.handbrakeEngaged = false;
	rig.sirenOn = true;
	rig.twoHandSupportLocked = true;
	rig.vehicleSteerOrLean = -0.42f;
	rig.vehicleThrottleBrake = 0.75f;
	rig.weaponAimMode = 2;
	rig.bodyAnim = { 122u, 0.92f, 0.45f, 1.15f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_PARTIAL };
	rig.heldWeaponPose.valid = true;
	rig.heldWeaponPose.handIndex = 1;
	rig.heldWeaponPose.weaponType = 7; // SniperRifle
	rig.heldWeaponPose.localPos = { 0.24f, 0.48f, 0.31f };
	rig.heldWeaponPose.localRot = AxisAngleQuat(0.2f, 0.9f, -0.3f, 0.85f);

	ByteWriter w(80);
	rig.Encode(w);
	assert(w.Size() == kVrRigSnapshotWireBytes);
	assert(kVrRigSnapshotWireBytes == 71);

	NetVrRigSnapshot decoded{};
	ByteReader r(w.Buffer().data(), w.Size());
	assert(decoded.Decode(r));
	assert(r.Remaining() == 0);
	assert(decoded.playerId == 3);
	assert(decoded.tickSeq == 4201);
	assert(std::fabs(decoded.rootPos.x - rig.rootPos.x) < 0.001f);
	assert(std::fabs(decoded.rootPos.y - rig.rootPos.y) < 0.001f);
	assert(std::fabs(decoded.rootPos.z - rig.rootPos.z) < 0.001f);
	assert(std::fabs(decoded.crouchFraction - rig.crouchFraction) < 0.03f);
	assert((decoded.postureFlags & VR_POSTURE_DUAL_WIELD) != 0);
	assert((decoded.postureFlags & VR_POSTURE_LASER_ON) != 0);
	assert(QuatAngularErrorDegrees(decoded.headRot, rig.headRot) < 0.15f);
	assert(QuatAngularErrorDegrees(decoded.leftHand.localRot, rig.leftHand.localRot) < 0.15f);
	assert(QuatAngularErrorDegrees(decoded.rightHand.localRot, rig.rightHand.localRot) < 0.15f);
	assert(decoded.leftHand.propKind == VrHandPropKind::Weapon && decoded.leftHand.weaponType == 4);
	assert(decoded.rightHand.propKind == VrHandPropKind::Weapon && decoded.rightHand.weaponType == 2);
	assert(decoded.inVehicle && decoded.vehicleNetId == 17 && decoded.vehicleSeat == 1);
	assert(decoded.sirenOn && decoded.twoHandSupportLocked && !decoded.handbrakeEngaged);
	assert(decoded.bodyAnim.Valid() && decoded.bodyAnim.animId == 122u);
	assert(std::fabs(decoded.bodyAnim.blendWeight - 0.92f) < 0.01f);
	assert(std::fabs(decoded.bodyAnim.normTime - 0.45f) < 0.01f);
	assert(std::fabs(decoded.bodyAnim.speed - 1.15f) < 0.02f);
	assert(decoded.bodyAnim.IsRunning() && decoded.bodyAnim.IsPartial());
	assert(decoded.heldWeaponPose.valid && decoded.heldWeaponPose.handIndex == 1 && decoded.heldWeaponPose.weaponType == 7);
	assert(std::fabs(decoded.heldWeaponPose.localPos.x - 0.24f) < 0.001f);
	assert(std::fabs(decoded.heldWeaponPose.localPos.y - 0.48f) < 0.001f);
	assert(std::fabs(decoded.heldWeaponPose.localPos.z - 0.31f) < 0.001f);
	assert(QuatAngularErrorDegrees(decoded.heldWeaponPose.localRot, rig.heldWeaponPose.localRot) < 0.15f);

	// Deterministic shotgun pellet spread: identical seed & index produces identical unit vector within cone.
	const Vec3 aim{ 0.0f, 1.0f, 0.0f };
	const Vec3 pel0a = ComputeShotgunPelletDir(aim, 12345u, 2u);
	const Vec3 pel0b = ComputeShotgunPelletDir(aim, 12345u, 2u);
	assert(std::fabs(pel0a.x - pel0b.x) < 1e-6f && std::fabs(pel0a.y - pel0b.y) < 1e-6f && std::fabs(pel0a.z - pel0b.z) < 1e-6f);
	const float pelLen = std::sqrt(pel0a.x * pel0a.x + pel0a.y * pel0a.y + pel0a.z * pel0a.z);
	assert(std::fabs(pelLen - 1.0f) < 1e-4f && pel0a.y > 0.99f);

	// Vehicle snapshot exact 34-byte size.
	NetVehicleSnapshot veh{};
	veh.entityId = 17;
	veh.leaseEpoch = 4;
	veh.modelId = 90;
	veh.tickSeq = 777;
	veh.position = { 120.0f, -680.0f, 25.0f };
	veh.orientation = AxisAngleQuat(0.0f, 0.0f, 1.0f, 0.9f);
	veh.linearVel = { 18.5f, -4.25f, 0.5f };
	veh.angularVel = { 0.1f, -0.2f, 1.4f };
	veh.health = 840;
	veh.steerAngle = 0.5f;
	veh.throttleBrake = 0.9f;
	veh.flags = 0x1234u;
	veh.damageMask = 0x5Au;

	ByteWriter vw(48);
	veh.Encode(vw);
	assert(vw.Size() == kVehicleSnapshotWireBytes);
	assert(kVehicleSnapshotWireBytes == 40);

	NetVehicleSnapshot vehOut{};
	ByteReader vr(vw.Buffer().data(), vw.Size());
	assert(vehOut.Decode(vr));
	assert(vehOut.entityId == 17 && vehOut.leaseEpoch == 4 && vehOut.health == 840);
	assert(QuatAngularErrorDegrees(vehOut.orientation, veh.orientation) < 0.15f);

	// Ambient ped snapshot variable wire size: 29 bytes (0 layers) .. 44 bytes (3 live anim layers).
	NetAmbientPedSnapshot ped{};
	ped.entityId = 55;
	ped.leaseEpoch = 2;
	ped.modelId = 14;
	ped.position = { -1140.0f, 120.0f, 18.0f };
	ped.velocity = { 1.4f, 0.0f, 0.0f };
	ped.headingRad = 2.1f;
	ped.animState = 7;
	ped.health = 95;
	ped.weaponAndFlags = 0x0102u;
	ped.animGroup = 15u; // ASSOCGRP_SEXYWOMAN

	ByteWriter pw(32);
	ped.Encode(pw);
	assert(pw.Size() == kAmbientPedSnapshotMinWireBytes);
	assert(kAmbientPedSnapshotMinWireBytes == 29);
	assert(ped.WireBytes() == 29);

	NetAmbientPedSnapshot pedOut{};
	ByteReader pr(pw.Buffer().data(), pw.Size());
	assert(pedOut.Decode(pr));
	assert(pedOut.entityId == 55 && pedOut.health == 95 && pedOut.animState == 7);
	assert(pedOut.animGroup == 15u && pedOut.animLayerCount == 0u);

	// Full 3-layer live animation-stack round-trip (44 bytes) + cross-platform animGroup clamping.
	ped.animGroup = 24u; // Exceeds kMaxSafeAnimGroup (18) -> clamped safely to 18.
	ped.animLayerCount = 3u;
	ped.animLayers[0] = { 58u, 0.90f, 0.35f, 1.00f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_PARTIAL };
	ped.animLayers[1] = { 1u,  0.70f, 0.80f, 1.25f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_REPEAT };
	ped.animLayers[2] = { 0u,  0.30f, 0.20f, 0.95f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_REPEAT };
	ByteWriter pw3(64);
	ped.Encode(pw3);
	assert(pw3.Size() == kAmbientPedSnapshotMaxWireBytes);
	assert(kAmbientPedSnapshotMaxWireBytes == 44);
	assert(ped.WireBytes() == 44);

	NetAmbientPedSnapshot pedOut3{};
	ByteReader pr3(pw3.Buffer().data(), pw3.Size());
	assert(pedOut3.Decode(pr3));
	assert(pr3.Remaining() == 0);
	assert(pedOut3.animGroup == kMaxSafeAnimGroup);
	assert(pedOut3.animLayerCount == 3u);
	assert(pedOut3.animLayers[0].animId == 58u && pedOut3.animLayers[0].IsPartial());
	assert(pedOut3.animLayers[1].animId == 1u && pedOut3.animLayers[1].IsRepeating());
	assert(std::fabs(pedOut3.animLayers[1].normTime - 0.80f) < 0.01f);
	assert(std::fabs(pedOut3.animLayers[1].speed - 1.25f) < 0.02f);
	assert(pedOut3.animLayers[2].animId == 0u && std::fabs(pedOut3.animLayers[2].blendWeight - 0.30f) < 0.01f);
}

void TestAntiWallClipHeadClamp()
{
	// Attempt to cheat by walking 3.0 m horizontally through a wall in roomscale.
	const Vec3 clamped = ClampHeadLocalOffset({ 3.0f, 4.0f, 2.0f });
	const float horiz = std::sqrt(clamped.x * clamped.x + clamped.y * clamped.y);
	assert(horiz <= 0.451f);
	assert(clamped.z <= 0.451f);

	// Verify encoder enforces the same clamp automatically on the wire.
	NetVrRigSnapshot cheat{};
	cheat.headLocalOffset = { 2.5f, 0.0f, -1.5f };
	ByteWriter w(64);
	cheat.Encode(w);
	NetVrRigSnapshot decoded{};
	ByteReader r(w.Buffer().data(), w.Size());
	assert(decoded.Decode(r));
	assert(std::fabs(decoded.headLocalOffset.x) <= 0.46f);
	assert(decoded.headLocalOffset.z >= -0.76f);
}

void TestSnapshotInterpolationAndBoundedExtrapolation()
{
	VrRigSnapshotBuffer buf;
	NetVrRigSnapshot s0{};
	s0.rootPos = { 0.0f, 0.0f, 10.0f };
	s0.velocity = { 10.0f, 0.0f, 0.0f };
	s0.headRot = AxisAngleQuat(0.0f, 0.0f, 1.0f, 0.0f);

	NetVrRigSnapshot s1 = s0;
	s1.rootPos = { 1.0f, 0.0f, 10.0f };
	s1.headRot = AxisAngleQuat(0.0f, 0.0f, 1.0f, 1.0f);

	buf.Push(100, s0);
	buf.Push(200, s1);

	// Render time 220 with 70 ms delay => sample at 150 ms (exact midpoint t=0.5).
	NetVrRigSnapshot mid{};
	assert(buf.Sample(220, mid, 70));
	assert(std::fabs(mid.rootPos.x - 0.5f) < 0.05f);
	const Quat expectedMidRot = AxisAngleQuat(0.0f, 0.0f, 1.0f, 0.5f);
	assert(QuatAngularErrorDegrees(mid.headRot, expectedMidRot) < 1.0f);

	// Bounded dead-reckoning: 500 ms after newest snapshot must cap at 100 ms extrapolation (+1.0 m).
	NetVrRigSnapshot extrap{};
	assert(buf.Sample(770, extrap, 70));
	assert(std::fabs(extrap.rootPos.x - 2.0f) < 0.05f);
}

void TestVehicleAndPedSnapshotBuffers()
{
	// Vehicle Hermite interpolation, Slerp orientation, steer/throttle lerp, and damped dead-reckoning.
	VehicleSnapshotBuffer vbuf;
	NetVehicleSnapshot v0{};
	v0.entityId = 10;
	v0.position = { 0.0f, 0.0f, 15.0f };
	v0.linearVel = { 20.0f, 0.0f, 0.0f };
	v0.orientation = AxisAngleQuat(0.0f, 0.0f, 1.0f, 0.0f);
	v0.steerAngle = -0.4f;
	v0.throttleBrake = 0.2f;
	v0.flags = NetVehicleSnapshot::PackFlags(7u, true, false, true, true, true, true);
	v0.damageMask = VEH_DMG_BONNET | VEH_DMG_BUMP_FRONT;
	assert(v0.LightsOn() && v0.EngineOn() && v0.SirenOn() && v0.HornOn() && v0.Braking() && v0.DriverModelId() == 7u);

	NetVehicleSnapshot v1 = v0;
	v1.position = { 2.0f, 0.0f, 15.0f }; // 20 m/s * 0.1 s = 2.0 m
	v1.orientation = AxisAngleQuat(0.0f, 0.0f, 1.0f, 0.8f);
	v1.steerAngle = 0.4f;
	v1.throttleBrake = 0.8f;

	vbuf.Push(1000, v0);
	vbuf.Push(1100, v1);

	NetVehicleSnapshot mid{};
	// renderServerTimeMs = 1160, interpDelay = 110 => target = 1050 (exact midpoint t=0.5)
	assert(vbuf.Sample(1160, mid, 110));
	assert(std::fabs(mid.position.x - 1.0f) < 0.03f);
	assert(std::fabs(mid.steerAngle - 0.0f) < 0.02f);
	assert(std::fabs(mid.throttleBrake - 0.5f) < 0.02f);
	assert(QuatAngularErrorDegrees(mid.orientation, AxisAngleQuat(0.0f, 0.0f, 1.0f, 0.4f)) < 1.0f);

	// Damped dead-reckoning past newest snapshot: at maxDt = 0.14s, displacement = 0.5 * 0.14 * 20 = 1.4 m (x = 3.4 m) and velocity -> 0.
	NetVehicleSnapshot extrap{};
	assert(vbuf.Sample(2000, extrap, 110));
	assert(std::fabs(extrap.position.x - 3.4f) < 0.05f);
	assert(std::fabs(extrap.linearVel.x) < 0.05f);

	// Ambient ped Hermite + shortest-arc angle wrap across +/- pi + live animation-stack interpolation.
	AmbientPedSnapshotBuffer pbuf;
	NetAmbientPedSnapshot p0{};
	p0.entityId = 20;
	p0.position = { 10.0f, 0.0f, 15.0f };
	p0.velocity = { 2.0f, 0.0f, 0.0f };
	p0.headingRad = 3.0f;
	p0.animGroup = 12u; // ASSOCGRP_WOMAN
	p0.animLayerCount = 2u;
	// Repeating walk cycle wrapping 0.90 -> 0.10 across 1.0 boundary, plus a fading-out idle chat partial.
	p0.animLayers[0] = { 0u, 0.80f, 0.90f, 1.0f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_REPEAT };
	p0.animLayers[1] = { 11u, 0.60f, 0.40f, 1.0f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_PARTIAL };

	NetAmbientPedSnapshot p1 = p0;
	p1.position = { 10.2f, 0.0f, 15.0f };
	p1.headingRad = -3.0f; // shortest arc across pi, NOT through 0!
	p1.animLayerCount = 2u;
	p1.animLayers[0] = { 0u, 0.40f, 0.10f, 1.2f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_REPEAT };
	p1.animLayers[1] = { 1u, 0.60f, 0.25f, 1.1f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_REPEAT };

	pbuf.Push(1000, p0);
	pbuf.Push(1100, p1);

	NetAmbientPedSnapshot pmid{};
	assert(pbuf.Sample(1170, pmid, 120)); // target = 1050 (t=0.5)
	assert(std::fabs(pmid.position.x - 10.1f) < 0.02f);
	assert(std::fabs(std::fabs(pmid.headingRad) - kPi) < 0.08f);
	assert(pmid.animLayerCount == 3u);
	// Partial layer (11) must be preserved during crossfade alongside walk (0) and run (1).
	bool sawWalk = false, sawRun = false, sawPartial = false;
	for(uint8_t i = 0; i < pmid.animLayerCount; ++i){
		const auto &l = pmid.animLayers[i];
		if(l.animId == 0u){
			sawWalk = true;
			assert(std::fabs(l.blendWeight - 0.60f) < 0.02f);
			// Wrap-aware midpoint between 0.90 and 0.10 is 0.00 (or 1.00), NOT 0.50!
			assert(l.normTime < 0.05f || l.normTime > 0.95f);
			assert(std::fabs(l.speed - 1.10f) < 0.02f);
		}else if(l.animId == 1u){
			sawRun = true;
			assert(std::fabs(l.blendWeight - 0.30f) < 0.02f);
		}else if(l.animId == 11u){
			sawPartial = true;
			assert(l.IsPartial());
			assert(std::fabs(l.blendWeight - 0.30f) < 0.02f);
		}
	}
	assert(sawWalk && sawRun && sawPartial);

	// Non-repeating one-shot restart (0.95 -> 0.05 without REPEAT flag) must NOT wrap backward through 0.0!
	NetPedAnimLayer shotA{ 58u, 1.0f, 0.95f, 1.0f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_PARTIAL };
	NetPedAnimLayer shotB{ 58u, 1.0f, 0.05f, 1.0f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_PARTIAL };
	const NetPedAnimLayer shotBefore = InterpolateSingleAnimLayer(shotA, shotB, 0.25f);
	const NetPedAnimLayer shotAfter = InterpolateSingleAnimLayer(shotA, shotB, 0.75f);
	assert(std::fabs(shotBefore.normTime - 0.95f) < 0.01f);
	assert(std::fabs(shotAfter.normTime - 0.05f) < 0.01f);

	std::printf("  vehicle & ambient ped Hermite/Slerp/anim-stack interpolation buffers PASS\n");
}

void TestAoiRelevancyAndStudioConfig()
{
	// 1. Per-client AOI tier profiles, near-ring parity, hysteresis, high-priority protection & distance-tiered intervals.
	const AoiTierProfile quest = ComputeAoiTierProfile(HostTier::StandaloneHeadset);
	const AoiTierProfile pcvr = ComputeAoiTierProfile(HostTier::DesktopPcvr);
	assert(quest.nearRadiusMeters == pcvr.nearRadiusMeters);
	assert(quest.farRadiusMeters < pcvr.farRadiusMeters);
	assert(quest.maxAmbientPeds < pcvr.maxAmbientPeds);
	assert(ComputeAoiSnapshotIntervalMs(HostTier::DesktopPcvr, 20.0f * 20.0f, false) == 30u);
	assert(ComputeAoiSnapshotIntervalMs(HostTier::DesktopPcvr, 90.0f * 90.0f, false) == 64u);
	assert(ComputeAoiSnapshotIntervalMs(HostTier::DesktopPcvr, 200.0f * 200.0f, false) == 195u);
	assert(ComputeAoiSnapshotIntervalMs(HostTier::StandaloneHeadset, 200.0f * 200.0f, true) == 30u);

	std::vector<AoiCandidate> cands{
		{ 1u, NetEntityKind::AmbientPed, { 25.0f, 0.0f, 15.0f }, false, false },  // Near ring: both Quest & PCVR
		{ 2u, NetEntityKind::AmbientPed, { 160.0f, 0.0f, 15.0f }, false, true },  // Inside Quest exit hysteresis (175 m)
		{ 3u, NetEntityKind::AmbientPed, { 185.0f, 0.0f, 15.0f }, false, false }, // Outside Quest (150 m), inside PCVR (260 m)
		{ 4u, NetEntityKind::Vehicle,    { 220.0f, 0.0f, 15.0f }, true,  false }, // High-priority player vehicle: both!
		{ 5u, NetEntityKind::AmbientPed, { 350.0f, 0.0f, 15.0f }, false, true }   // Far outside both -> despawn!
	};
	const AoiRelevancyDiff qDiff = EvaluatePeerAoiRelevancy(HostTier::StandaloneHeadset, { 0.0f, 0.0f, 15.0f }, cands);
	assert(qDiff.relevant.count(1u) == 1u);
	assert(qDiff.relevant.count(2u) == 1u); // Retained by hysteresis
	assert(qDiff.relevant.count(3u) == 0u); // Culled on Quest
	assert(qDiff.relevant.count(4u) == 1u); // High-priority player car kept
	assert(qDiff.relevant.count(5u) == 0u); // Despawned

	const AoiRelevancyDiff pDiff = EvaluatePeerAoiRelevancy(HostTier::DesktopPcvr, { 0.0f, 0.0f, 15.0f }, cands);
	assert(pDiff.relevant.count(1u) == 1u);
	assert(pDiff.relevant.count(2u) == 1u);
	assert(pDiff.relevant.count(3u) == 1u); // Kept on PCVR!
	assert(pDiff.relevant.count(4u) == 1u);
	assert(pDiff.relevant.count(5u) == 0u);

	// 2. Net-Studio saved configuration INI serialize/parse/clamp round-trip.
	NetStudioSavedConfig cfg{};
	cfg.serverName = "Portland Night Crew";
	cfg.port = 24500u;
	cfg.maxPlayers = 12u;
	cfg.modeIdx = 3;
	cfg.arenaIdx = 2;
	cfg.trafficIdx = 2;
	cfg.wantedIdx = 1;
	cfg.maxWantedStars = 4;
	cfg.allowCheats = true;
	cfg.voiceIdx = 1;
	cfg.brokerIp = "10.0.0.5";
	cfg.brokerPort = 23319u;
	cfg.showWorld = false;
	cfg.dualPov = true;
	cfg.showSyncLabels = false;
	cfg.showRadar = true;
	cfg.hmdFovDeg = 104.5f;
	cfg.timeOfDayHour = 21.5f;
	cfg.advanceClock = true;
	cfg.weather = 2;

	const std::string ini = SerializeNetStudioConfig(cfg);
	NetStudioSavedConfig parsed{};
	assert(ParseNetStudioConfig(ini, parsed));
	assert(parsed.serverName == "Portland Night Crew");
	assert(parsed.port == 24500u && parsed.maxPlayers == 12u);
	assert(parsed.modeIdx == 3 && parsed.arenaIdx == 2 && parsed.trafficIdx == 2);
	assert(parsed.wantedIdx == 1 && parsed.maxWantedStars == 4 && parsed.allowCheats);
	assert(parsed.voiceIdx == 1 && parsed.brokerIp == "10.0.0.5" && parsed.brokerPort == 23319u);
	assert(!parsed.showWorld && parsed.dualPov && !parsed.showSyncLabels && parsed.showRadar);
	assert(std::fabs(parsed.hmdFovDeg - 104.5f) < 0.05f);
	assert(std::fabs(parsed.timeOfDayHour - 21.5f) < 0.05f);
	assert(parsed.advanceClock && parsed.weather == 2);

	std::printf("  AOI relevancy tier budgets & Net-Studio config round-trip PASS\n");
}

void TestMultiAnchorWorldStreaming()
{
	// 1. Island classification across Portland, Staunton, and Shoreside Vale.
	assert(ClassifyLibertyIsland({ 900.0f, -400.0f, 15.0f }) == LibertyIsland::Portland);
	assert(ClassifyLibertyIsland({ 120.0f, -500.0f, 25.0f }) == LibertyIsland::Staunton);
	assert(ClassifyLibertyIsland({ -800.0f, -200.0f, 20.0f }) == LibertyIsland::Shoreside);

	// 2. Player clustering: 2 nearby Portland players merge into 1 cluster, Staunton & Shoreside form separate clusters.
	std::vector<Vec3> players{
		{ 900.0f, -400.0f, 15.0f },
		{ 940.0f, -420.0f, 15.0f }, // 44.7 m from player 0 -> merges
		{ 120.0f, -500.0f, 25.0f }, // Staunton -> cluster 1
		{ -800.0f, -200.0f, 20.0f } // Shoreside -> cluster 2
	};
	auto clusters = BuildStreamingClusters(players, nullptr, 180.0f);
	assert(clusters.size() == 3u);
	assert(clusters[0].playerCount == 2u && clusters[0].island == LibertyIsland::Portland);
	assert(std::fabs(clusters[0].center.x - 920.0f) < 0.05f);
	assert(clusters[1].playerCount == 1u && clusters[1].island == LibertyIsland::Staunton);
	assert(clusters[2].playerCount == 1u && clusters[2].island == LibertyIsland::Shoreside);

	// Fallback spectator cluster when 0 players are connected.
	const Vec3 flycam{ 880.0f, -420.0f, 28.0f };
	auto emptyClusters = BuildStreamingClusters({}, &flycam, 180.0f);
	assert(emptyClusters.size() == 1u && emptyClusters[0].playerCount == 0u);

	// 3. Fair per-cluster pool budgets within safe re3 global ceilings (no cluster starvation!).
	AllocateClusterPoolBudgets(clusters, HostTier::DesktopPcvr, TrafficDensityMode::Normal);
	uint16_t sumVeh = 0, sumPed = 0;
	for(const auto &c : clusters){
		assert(c.vehicleBudget >= 4u && c.pedBudget >= 4u);
		sumVeh += c.vehicleBudget;
		sumPed += c.pedBudget;
	}
	assert(sumVeh <= kSafeServerMaxBridgedVehicles && sumPed <= kSafeServerMaxBridgedPeds);
	assert(clusters[0].vehicleBudget >= clusters[1].vehicleBudget); // 2-player cluster >= 1-player cluster

	auto questClusters = clusters;
	AllocateClusterPoolBudgets(questClusters, HostTier::StandaloneHeadset, TrafficDensityMode::Normal);
	uint16_t qSumVeh = 0, qSumPed = 0;
	for(const auto &c : questClusters){ qSumVeh += c.vehicleBudget; qSumPed += c.pedBudget; }
	assert(qSumVeh <= 24u && qSumPed <= 20u);

	auto offClusters = clusters;
	AllocateClusterPoolBudgets(offClusters, HostTier::DesktopPcvr, TrafficDensityMode::Off);
	for(const auto &c : offClusters)
		assert(c.vehicleBudget == 0u && c.pedBudget == 0u);

	// 4. Owning cluster lookup & multi-cluster pruning (entity near Staunton must NOT be pruned!).
	assert(FindOwningClusterIndex({ 140.0f, -490.0f, 25.0f }, clusters, 205.0f) == 1);
	assert(!ShouldPruneFromAllClusters({ 140.0f, -490.0f, 25.0f }, clusters, 235.0f));
	assert(ShouldPruneFromAllClusters({ -350.0f, 600.0f, 15.0f }, clusters, 235.0f));

	// 5. Round-robin scheduler: dwell time while populating, fast-track starving cluster,
	//    quick yield once active cluster hits budget, and calm dwell when all clusters are full.
	MultiAnchorScheduler sched(1000u);
	clusters[0].currentVehicles = 8u; clusters[0].currentPeds = 6u; // Still below budget
	clusters[1].currentVehicles = 0u; clusters[1].currentPeds = 0u; // Starving Staunton cluster!
	clusters[2].currentVehicles = 5u; clusters[2].currentPeds = 4u;
	assert(sched.SelectActiveClusterIndex(clusters, 1000u) == 0);
	assert(sched.SelectActiveClusterIndex(clusters, 1300u) == 0); // Still inside 600 ms dwell window (no thrash!)
	assert(sched.SelectActiveClusterIndex(clusters, 1650u) == 1); // Fast-tracks starving cluster 1 after 600 ms

	// Once cluster 1 hits full budget, yields quickly (250 ms) to still-needy cluster 2!
	clusters[1].currentVehicles = clusters[1].vehicleBudget;
	clusters[1].currentPeds = clusters[1].pedBudget;
	assert(sched.SelectActiveClusterIndex(clusters, 1800u) == 1); // < 250 ms
	assert(sched.SelectActiveClusterIndex(clusters, 1950u) == 2); // Yields to needy cluster 2

	// Once all clusters meet full budget, dwells calmly (>= 2000 ms) without ping-ponging islands.
	clusters[0].currentVehicles = clusters[0].vehicleBudget; clusters[0].currentPeds = clusters[0].pedBudget;
	clusters[2].currentVehicles = clusters[2].vehicleBudget; clusters[2].currentPeds = clusters[2].pedBudget;
	assert(sched.SelectActiveClusterIndex(clusters, 3000u) == 2); // Still calm (< 2000 ms)
	assert(sched.SelectActiveClusterIndex(clusters, 4000u) == 0); // Calmly rotates after 2000 ms

	std::printf("  multi-anchor clustering, fair pool budgets & round-robin scheduler PASS\n");
}

void TestProjectileAndFlamethrowerSync()
{
	// 1. WeaponType <-> NetProjectileType mapping & specs.
	NetProjectileType pt = NetProjectileType::Grenade;
	assert(WeaponTypeToProjectileType(kWeaponTypeGrenade, pt) && pt == NetProjectileType::Grenade);
	assert(WeaponTypeToProjectileType(kWeaponTypeMolotov, pt) && pt == NetProjectileType::Molotov);
	assert(WeaponTypeToProjectileType(kWeaponTypeRocketLauncher, pt) && pt == NetProjectileType::Rocket);
	assert(!WeaponTypeToProjectileType(kWeaponTypeFlamethrower, pt));
	assert(GetProjectileSpec(NetProjectileType::Rocket).gravityMps2 == 0.0f);
	assert(GetProjectileSpec(NetProjectileType::Molotov).groundFireCount == 4u);

	// 2. NetProjectileEvent wire round-trip & safety clamping (speed cap & NaN rejection).
	NetProjectileEvent ev{};
	ev.op = NetProjectileOp::Launch;
	ev.type = NetProjectileType::Grenade;
	ev.instigatorPlayerId = 3u;
	ev.projectileId = 42u;
	ev.clientSeq = 7u;
	ev.fuseRemainingMs = 1950u;
	ev.position = { 910.25f, -412.5f, 16.2f };
	ev.velocity = { 12.5f, -6.0f, 7.25f };
	ByteWriter w(48);
	ev.Encode(w);
	ByteReader r(w.Buffer().data(), w.Size());
	NetProjectileEvent dec{};
	assert(dec.Decode(r));
	assert(dec.op == NetProjectileOp::Launch && dec.type == NetProjectileType::Grenade);
	assert(dec.instigatorPlayerId == 3u && dec.projectileId == 42u && dec.clientSeq == 7u);
	assert(dec.fuseRemainingMs == 1950u);
	assert(std::fabs(dec.position.x - 910.25f) < 1e-4f && std::fabs(dec.velocity.z - 7.25f) < 1e-4f);

	// Overspeed velocity clamped to <= 150 m/s.
	NetProjectileEvent fast = ev;
	fast.velocity = { 500.0f, 0.0f, 0.0f };
	ByteWriter w2(48);
	fast.Encode(w2);
	ByteReader r2(w2.Buffer().data(), w2.Size());
	NetProjectileEvent decFast{};
	assert(decFast.Decode(r2));
	assert(std::fabs(decFast.velocity.x - 150.0f) < 0.05f);

	// 3. Blast falloff & impulse physics.
	const BlastEvaluation directRpg = EvaluateBlastFalloff(
		NetProjectileType::Rocket, { 100.0f, 100.0f, 15.0f }, { 101.0f, 100.0f, 15.0f }, true, false);
	assert(directRpg.inRange && directRpg.damage > 800u && directRpg.impulseMps.x > 0.0f && directRpg.impulseMps.z > 1.5f);
	const BlastEvaluation farMiss = EvaluateBlastFalloff(
		NetProjectileType::Grenade, { 100.0f, 100.0f, 15.0f }, { 125.0f, 100.0f, 15.0f }, false, false);
	assert(!farMiss.inRange && farMiss.damage == 0u);

	// 4. Deterministic Molotov fire cluster (4 spots around detonation).
	const auto spots = ComputeMolotovFireSpots({ 900.0f, -400.0f, 15.0f }, 17u);
	assert(spots.size() == 4u);
	assert(std::fabs(spots[0].x - 900.0f) < 1e-4f && std::fabs(spots[0].y + 400.0f) < 1e-4f);
	for(size_t i = 1; i < spots.size(); ++i){
		const float d = std::hypot(spots[i].x - 900.0f, spots[i].y + 400.0f);
		assert(d >= 1.2f && d <= 2.4f);
	}

	// 5. Flamethrower cone hit geometry.
	const FlameConeHit hitInCone = EvaluateFlamethrowerCone(
		{ 0.0f, 0.0f, 1.4f }, { 0.0f, 1.0f, 0.0f }, 7.2f, { 0.35f, 4.0f, 1.4f }, 0.45f);
	assert(hitInCone.hit && hitInCone.intensity > 0.5f);
	const FlameConeHit missBehind = EvaluateFlamethrowerCone(
		{ 0.0f, 0.0f, 1.4f }, { 0.0f, 1.0f, 0.0f }, 7.2f, { 0.0f, -2.0f, 1.4f }, 0.45f);
	assert(!missBehind.hit);
	const FlameConeHit missWide = EvaluateFlamethrowerCone(
		{ 0.0f, 0.0f, 1.4f }, { 0.0f, 1.0f, 0.0f }, 7.2f, { 3.5f, 4.0f, 1.4f }, 0.45f);
	assert(!missWide.hit);

	// 6. Ballistic step (grenade falls under gravity; rocket flies level).
	Vec3 gPos{ 0.0f, 0.0f, 10.0f }, gVel{ 10.0f, 0.0f, 5.0f };
	StepBallisticProjectile(NetProjectileType::Grenade, gPos, gVel, 0.1f);
	assert(gVel.z < 3.5f && gPos.x > 0.9f);
	Vec3 rPos{ 0.0f, 0.0f, 10.0f }, rVel{ 0.0f, 60.0f, 0.0f };
	StepBallisticProjectile(NetProjectileType::Rocket, rPos, rVel, 0.1f);
	assert(std::fabs(rVel.z) < 1e-4f && std::fabs(rPos.y - 6.0f) < 1e-3f);

	std::printf("  projectile wire codec, blast falloff, molotov fire cluster & flamethrower cone PASS\n");
}

void TestDriveByAndPassengerPolish()
{
	// 1. 4-door mapping & friendly Co-op teammate auto-passenger boarding policy.
	assert(DoorSideForSeat(0) == VehicleDoorSide::DriverLeft);
	assert(DoorSideForSeat(1) == VehicleDoorSide::PassengerRight);
	assert(DoorSideForSeat(2) == VehicleDoorSide::RearLeft);
	assert(DoorSideForSeat(3) == VehicleDoorSide::RearRight);
	assert(ShouldAutoBoardFriendlyPassenger(true, 0u, 0u, true));
	assert(!ShouldAutoBoardFriendlyPassenger(true, 0u, 1u, true));   // Enemy team -> carjack allowed
	assert(!ShouldAutoBoardFriendlyPassenger(false, 0u, 0u, true));  // FFA -> carjack allowed

	// 2. Horizon-level seat pose with vehicle-specific frontSeatOverride (e.g. pitched car on ramp!).
	const Vec3 frontSeat{ 0.52f, 0.18f, 0.26f };
	const float pitch = 0.25f;
	const Vec3 pitchedFwd{ 0.0f, std::cos(pitch), std::sin(pitch) };
	const Vec3 pitchedUp{ 0.0f, -std::sin(pitch), std::cos(pitch) };
	const PassengerSeatPose rearRight = ComputePassengerSeatWorldPose(
		{ 100.0f, 200.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, pitchedFwd, pitchedUp, 3u, &frontSeat);
	assert(rearRight.seatIndex == 3u);
	assert(std::fabs(rearRight.horizonForward.z) < 1e-5f); // Zero horizon tilt!
	assert(std::fabs(rearRight.horizonRight.z) < 1e-5f);
	assert(rearRight.worldPos.x > 100.45f);

	// 3. PassengerComfortFilter: smooth 280 ms entry glide, pothole Z damping, and <= 0.16 m XY cabin clamp.
	PassengerComfortFilter filter;
	filter.BeginEnterTransition({ 101.5f, 200.0f, 15.0f });
	assert(filter.IsEntering());
	filter.Update({ 100.5f, 200.0f, 15.3f }, 0.07f);
	Vec3 mid = filter.Update({ 100.5f, 200.0f, 15.3f }, 0.07f);
	assert(filter.IsEntering());
	assert(mid.x > 100.8f && mid.x < 101.2f); // Midway through cubic ease (140 ms / 280 ms)
	filter.Update({ 100.5f, 200.0f, 15.3f }, 0.08f);
	Vec3 end = filter.Update({ 100.5f, 200.0f, 15.3f }, 0.08f);
	assert(!filter.IsEntering());
	assert(std::fabs(end.x - 100.5f) < 1e-3f);

	// Sudden 0.20 m curb bump is smoothly damped (< 25% transmitted on a single 16 ms frame).
	Vec3 afterBump = filter.Update({ 100.5f, 200.0f, 15.50f }, 0.016f);
	assert(afterBump.z - 15.3f < 0.05f);
	// Large vertical jump stays clamped within kMaxZLagMeters (0.22 m) of cabin seat.
	Vec3 afterJump = filter.Update({ 100.5f, 200.0f, 15.90f }, 0.016f);
	assert(std::fabs(15.90f - afterJump.z) <= PassengerComfortFilter::kMaxZLagMeters + 1e-3f);
	// High-speed lateral jerk stays clamped within kMaxXyLagMeters (0.16 m) of cabin seat.
	Vec3 afterTurn = filter.Update({ 101.5f, 200.0f, 15.90f }, 0.016f);
	assert(std::fabs(101.5f - afterTurn.x) <= PassengerComfortFilter::kMaxXyLagMeters + 1e-3f);

	// 4. Exterior drive-by muzzle geometry clears car chassis on left, right, and forward shots.
	const DriveByShotGeometry leftShot = ComputeDriveByMuzzleAndDir(
		{ 100.0f, 200.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 0u, 1);
	assert(leftShot.muzzlePos.x <= 98.9f && leftShot.aimDir.x < -0.99f);
	const DriveByShotGeometry rightShot = ComputeDriveByMuzzleAndDir(
		{ 100.0f, 200.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 1u, 2);
	assert(rightShot.muzzlePos.x >= 101.1f && rightShot.aimDir.x > 0.99f);
	const DriveByShotGeometry fwdShot = ComputeDriveByMuzzleAndDir(
		{ 100.0f, 200.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 0u, 0);
	assert(fwdShot.muzzlePos.y >= 201.5f && fwdShot.aimDir.y > 0.99f);

	// 5. Door-side exit offset lands directly beside each seat's own door (not meters away).
	const Vec3 exitFrontSeat{ 0.46f, 0.15f, 0.20f };
	const Vec3 exitRF = ComputeDoorSideExitLocalOffset(1u, 0.90f, &exitFrontSeat, 0.46f);
	const Vec3 exitLR = ComputeDoorSideExitLocalOffset(2u, 0.90f, &exitFrontSeat, 0.46f);
	const Vec3 exitRR = ComputeDoorSideExitLocalOffset(3u, 0.90f, &exitFrontSeat, 0.46f);
	assert(std::fabs(exitRF.x - 1.36f) < 1e-3f && std::fabs(exitRF.y - 0.15f) < 1e-3f);
	assert(std::fabs(exitLR.x + 1.36f) < 1e-3f && std::fabs(exitLR.y - (0.15f - 0.80f)) < 1e-3f);
	assert(std::fabs(exitRR.x - 1.36f) < 1e-3f && std::fabs(exitRR.y - (0.15f - 0.80f)) < 1e-3f);

	// 6. Smooth animated enter & exit transition curves swing door open, glide smoothly, and complete cleanly.
	const auto entOpen = EvaluatePassengerEnterTransition(0.12f);
	assert(entOpen.openingDoorPhase && !entOpen.completed && entOpen.doorOpenRatio > 0.4f && entOpen.slideAlpha == 0.0f);
	const auto entMid = EvaluatePassengerEnterTransition(0.51f);
	assert(!entMid.openingDoorPhase && !entMid.completed && entMid.doorOpenRatio == 1.0f && entMid.slideAlpha > 0.4f && entMid.slideAlpha < 0.6f);
	const auto entDone = EvaluatePassengerEnterTransition(0.80f);
	assert(entDone.completed && entDone.slideAlpha == 1.0f && entDone.doorOpenRatio < 0.5f);

	const auto exOpen = EvaluatePassengerExitTransition(0.05f);
	assert(exOpen.openingDoorPhase && !exOpen.completed && exOpen.doorOpenRatio > 0.05f && exOpen.slideAlpha == 0.0f);
	const auto exMid = EvaluatePassengerExitTransition(0.30f);
	assert(!exMid.openingDoorPhase && !exMid.completed && exMid.doorOpenRatio == 1.0f && exMid.slideAlpha > 0.4f && exMid.slideAlpha < 0.6f);
	const auto exDone = EvaluatePassengerExitTransition(0.55f);
	assert(exDone.completed && exDone.slideAlpha == 1.0f && exDone.doorOpenRatio == 1.0f);

	std::printf("  drive-by geometry, 4-door mapping, friendly passenger board, enter/exit curves & comfort filter PASS\n");
}

} // namespace

int main()
{
	std::printf("Running test-net-quantize...\n");
	TestQuaternionSmallestThreeAccuracy();
	TestWireSizesAndRoundTrip();
	TestAntiWallClipHeadClamp();
	TestSnapshotInterpolationAndBoundedExtrapolation();
	TestVehicleAndPedSnapshotBuffers();
	TestAoiRelevancyAndStudioConfig();
	TestMultiAnchorWorldStreaming();
	TestProjectileAndFlamethrowerSync();
	TestDriveByAndPassengerPolish();
	std::printf("test-net-quantize PASS\n");
	return 0;
}
