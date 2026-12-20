#include "NetQuantize.h"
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

	ByteWriter w(64);
	rig.Encode(w);
	assert(w.Size() == kVrRigSnapshotWireBytes);
	assert(kVrRigSnapshotWireBytes == 48);

	NetVrRigSnapshot decoded{};
	ByteReader r(w.Buffer().data(), w.Size());
	assert(decoded.Decode(r));
	assert(r.Remaining() == 0);
	assert(decoded.playerId == 3);
	assert(decoded.tickSeq == 4201);
	assert(std::fabs(decoded.rootPos.x - rig.rootPos.x) < 0.09f);
	assert(std::fabs(decoded.rootPos.y - rig.rootPos.y) < 0.09f);
	assert(std::fabs(decoded.rootPos.z - rig.rootPos.z) < 0.02f);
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
	assert(kVehicleSnapshotWireBytes == 34);

	NetVehicleSnapshot vehOut{};
	ByteReader vr(vw.Buffer().data(), vw.Size());
	assert(vehOut.Decode(vr));
	assert(vehOut.entityId == 17 && vehOut.leaseEpoch == 4 && vehOut.health == 840);
	assert(QuatAngularErrorDegrees(vehOut.orientation, veh.orientation) < 0.15f);

	// Ambient ped snapshot exact 20-byte size.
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

	ByteWriter pw(32);
	ped.Encode(pw);
	assert(pw.Size() == kAmbientPedSnapshotWireBytes);
	assert(kAmbientPedSnapshotWireBytes == 20);

	NetAmbientPedSnapshot pedOut{};
	ByteReader pr(pw.Buffer().data(), pw.Size());
	assert(pedOut.Decode(pr));
	assert(pedOut.entityId == 55 && pedOut.health == 95 && pedOut.animState == 7);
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
	v0.flags = NetVehicleSnapshot::PackFlags(7u, true, false, true, true);
	v0.damageMask = VEH_DMG_BONNET | VEH_DMG_BUMP_FRONT;
	assert(v0.LightsOn() && v0.EngineOn() && v0.SirenOn() && v0.DriverModelId() == 7u);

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

	// Ambient ped Hermite + shortest-arc angle wrap across +/- pi.
	AmbientPedSnapshotBuffer pbuf;
	NetAmbientPedSnapshot p0{};
	p0.entityId = 20;
	p0.position = { 10.0f, 0.0f, 15.0f };
	p0.velocity = { 2.0f, 0.0f, 0.0f };
	p0.headingRad = 3.0f;

	NetAmbientPedSnapshot p1 = p0;
	p1.position = { 10.2f, 0.0f, 15.0f };
	p1.headingRad = -3.0f; // shortest arc across pi, NOT through 0!

	pbuf.Push(1000, p0);
	pbuf.Push(1100, p1);

	NetAmbientPedSnapshot pmid{};
	assert(pbuf.Sample(1170, pmid, 120)); // target = 1050 (t=0.5)
	assert(std::fabs(pmid.position.x - 10.1f) < 0.02f);
	assert(std::fabs(std::fabs(pmid.headingRad) - kPi) < 0.08f);
	std::printf("  vehicle & ambient ped Hermite/Slerp/damped-extrapolation buffers PASS\n");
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
	std::printf("test-net-quantize PASS\n");
	return 0;
}
