#include "NetCoordinator.h"
#include "NetManifest.h"

#include <cassert>
#include <cstdio>
#include <vector>

using namespace lcvr::net;

namespace {

void TestManifestCompatibilityRules()
{
	SessionManifest server{};
	server.engine = EngineVariant::Classic;
	server.weapons = WeaponTableVariant::StockGta3;
	server.assetPack = AssetPackVariant::PcClassicRigid;
	server.handlingHash = 0x11223344u;
	server.allowedScriptManifestHash = 0;
	server.locomotion = LocomotionPolicy::SmoothOnly;
	server.hostTier = HostTier::DedicatedServer;

	// Mixed PC Classic rigid + Original Xbox skinned clients MUST be accepted together!
	SessionManifest xboxQuestClient = server;
	xboxQuestClient.assetPack = AssetPackVariant::OriginalXboxSkinned;
	xboxQuestClient.hostTier = HostTier::StandaloneHeadset;
	xboxQuestClient.clientRequiresTeleportOnly = false;
	auto v = ValidateClientCompatibility(server, xboxQuestClient);
	assert(v.compatible && v.reason == RejectReason::None);

	// Mismatched protocol version rejected.
	SessionManifest badProto = xboxQuestClient;
	badProto.protocolVersion = kProtocolVersion + 1;
	v = ValidateClientCompatibility(server, badProto);
	assert(!v.compatible && v.reason == RejectReason::ProtocolMismatch);

	// Mismatched Classic vs Upstate engine rejected.
	SessionManifest upstateClient = xboxQuestClient;
	upstateClient.engine = EngineVariant::Upstate;
	v = ValidateClientCompatibility(server, upstateClient);
	assert(!v.compatible && v.reason == RejectReason::EngineVariantMismatch);

	// Mismatched weapon table (Stock vs Tri-Pack III) rejected.
	SessionManifest tripackClient = xboxQuestClient;
	tripackClient.weapons = WeaponTableVariant::TriPack3;
	v = ValidateClientCompatibility(server, tripackClient);
	assert(!v.compatible && v.reason == RejectReason::WeaponTableMismatch);

	// Mismatched handling hash rejected.
	SessionManifest badHandling = xboxQuestClient;
	badHandling.handlingHash = 0xDEADBEEFu;
	v = ValidateClientCompatibility(server, badHandling);
	assert(!v.compatible && v.reason == RejectReason::HandlingMismatch);

	// Unauthorized client CLEO/Lua script manifest rejected.
	SessionManifest moddedClient = xboxQuestClient;
	moddedClient.allowedScriptManifestHash = 0x9999u;
	v = ValidateClientCompatibility(server, moddedClient);
	assert(!v.compatible && v.reason == RejectReason::UnauthorizedScripts);

	// Teleport-only client rejected in SmoothOnly PvP lobby, accepted in UnrestrictedDash Co-op.
	SessionManifest tpClient = xboxQuestClient;
	tpClient.clientRequiresTeleportOnly = true;
	v = ValidateClientCompatibility(server, tpClient);
	assert(!v.compatible && v.reason == RejectReason::LocomotionDisallowed);

	server.locomotion = LocomotionPolicy::UnrestrictedDash;
	v = ValidateClientCompatibility(server, tpClient);
	assert(v.compatible && v.reason == RejectReason::None);
}

void TestMonocypherX25519AeadAndReplayWindow()
{
	uint8_t clientSeed[32]{};
	uint8_t serverSeed[32]{};
	uint8_t clientNonce[16]{};
	uint8_t serverNonce[16]{};
	FillSecureRandom(clientSeed, 32, 0xAAAA1111u);
	FillSecureRandom(serverSeed, 32, 0xBBBB2222u);
	FillSecureRandom(clientNonce, 16, 0xCCCC3333u);
	FillSecureRandom(serverNonce, 16, 0xDDDD4444u);

	NetSessionCrypto clientCrypto;
	NetSessionCrypto serverCrypto;
	clientCrypto.GenerateKeyPairFromSeed(clientSeed);
	serverCrypto.GenerateKeyPairFromSeed(serverSeed);

	assert(clientCrypto.DeriveSessionKeys(false, serverCrypto.PublicKey().data(), clientNonce, serverNonce));
	assert(serverCrypto.DeriveSessionKeys(true, clientCrypto.PublicKey().data(), clientNonce, serverNonce));

	// Seal & Open round-trip.
	const std::vector<uint8_t> payload = { 0x10, 0x20, 0x30, 0x40, 0x55, 0x66 };
	std::vector<uint8_t> env1;
	assert(clientCrypto.SealPacket(payload.data(), payload.size(), static_cast<uint8_t>(Channel::Snapshots), env1));
	assert(env1.size() == payload.size() + NetSessionCrypto::kEnvelopeOverhead);

	// Tampered ciphertext MUST be rejected and MUST NOT poison replay window.
	std::vector<uint8_t> tampered = env1;
	tampered.back() ^= 0x01u;
	std::vector<uint8_t> plainOut;
	assert(!serverCrypto.OpenPacket(tampered.data(), tampered.size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));

	// Wrong channel AAD tag MUST be rejected.
	assert(!serverCrypto.OpenPacket(env1.data(), env1.size(), static_cast<uint8_t>(Channel::Control), plainOut));

	// Authentic packet passes after tamper rejection!
	assert(serverCrypto.OpenPacket(env1.data(), env1.size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));
	assert(plainOut == payload);

	// Exact replay of env1 MUST be rejected by the 64-bit sliding window.
	assert(!serverCrypto.OpenPacket(env1.data(), env1.size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));

	// Out-of-order delivery within 64-packet window passes, while >64-old packet is rejected.
	std::vector<std::vector<uint8_t>> envs;
	for(int i = 0; i < 70; ++i){
		std::vector<uint8_t> e;
		assert(clientCrypto.SealPacket(payload.data(), payload.size(), static_cast<uint8_t>(Channel::Snapshots), e));
		envs.push_back(std::move(e));
	}
	// Accept newest (seq 71), then seq 65 (within window -> PASS), then seq 2 (69 behind -> REJECT).
	assert(serverCrypto.OpenPacket(envs[69].data(), envs[69].size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));
	assert(serverCrypto.OpenPacket(envs[63].data(), envs[63].size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));
	assert(!serverCrypto.OpenPacket(envs[0].data(), envs[0].size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));

	// Per-channel replay isolation: a delayed reliable Control packet MUST NOT be evicted
	// by 100+ unreliable Snapshots/AmbientVoice packets arriving first!
	std::vector<uint8_t> ctrlEnv;
	const std::vector<uint8_t> ctrlPayload = { 0x10, 0x20, 0x30, 0x40 };
	assert(clientCrypto.SealPacket(ctrlPayload.data(), ctrlPayload.size(), static_cast<uint8_t>(Channel::Control), ctrlEnv));
	for(int i = 0; i < 100; ++i){
		std::vector<uint8_t> snapEnv, voiceEnv;
		assert(clientCrypto.SealPacket(payload.data(), payload.size(), static_cast<uint8_t>(Channel::Snapshots), snapEnv));
		assert(clientCrypto.SealPacket(payload.data(), payload.size(), static_cast<uint8_t>(Channel::AmbientVoice), voiceEnv));
		assert(serverCrypto.OpenPacket(snapEnv.data(), snapEnv.size(), static_cast<uint8_t>(Channel::Snapshots), plainOut));
		assert(serverCrypto.OpenPacket(voiceEnv.data(), voiceEnv.size(), static_cast<uint8_t>(Channel::AmbientVoice), plainOut));
	}
	assert(serverCrypto.OpenPacket(ctrlEnv.data(), ctrlEnv.size(), static_cast<uint8_t>(Channel::Control), plainOut));
	assert(plainOut == ctrlPayload);
	// Replaying the same Control packet still fails on Channel::Control's own window.
	assert(!serverCrypto.OpenPacket(ctrlEnv.data(), ctrlEnv.size(), static_cast<uint8_t>(Channel::Control), plainOut));

	// Low-order all-zero Curve25519 peer public key must be rejected.
	uint8_t zeroPub[32]{};
	NetSessionCrypto badPeer;
	badPeer.GenerateKeyPairFromSeed(clientSeed);
	assert(!badPeer.DeriveSessionKeys(false, zeroPub, clientNonce, serverNonce));
}

void TestManifestPortlandCheatsAndMaxWantedSerialization()
{
	SessionManifest m{};
	assert(m.unlockAllIslands == true);
	m.arena = ArenaMapId::Portland;
	m.wanted = WantedPolicy::SharedCoop;
	m.allowCheats = true;
	m.maxWantedStars = 3;
	m.unlockAllIslands = false;

	ByteWriter w(64);
	m.Serialize(w);

	SessionManifest decoded{};
	ByteReader r(w.Buffer().data(), w.Buffer().size());
	assert(decoded.Deserialize(r));
	assert(decoded.arena == ArenaMapId::Portland);
	assert(decoded.wanted == WantedPolicy::SharedCoop);
	assert(decoded.allowCheats == true);
	assert(decoded.maxWantedStars == 3);
	assert(decoded.unlockAllIslands == false);

	// Client with different pre-join local cheat/max-wanted/island defaults must still be accepted
	// (clients adopt server-authoritative rules from ServerWelcome).
	SessionManifest clientDefaults = m;
	clientDefaults.allowCheats = false;
	clientDefaults.maxWantedStars = 6;
	clientDefaults.unlockAllIslands = true;
	const auto verdict = ValidateClientCompatibility(m, clientDefaults);
	assert(verdict.compatible && verdict.reason == RejectReason::None);

	// Out-of-range maxWantedStars (0 or 7) MUST be rejected by Deserialize.
	for(uint8_t badStars : { static_cast<uint8_t>(0u), static_cast<uint8_t>(7u) }){
		SessionManifest bad = m;
		bad.maxWantedStars = badStars;
		ByteWriter bw(64);
		bad.Serialize(bw);
		SessionManifest out{};
		ByteReader br(bw.Buffer().data(), bw.Buffer().size());
		assert(!out.Deserialize(br));
	}
}

} // namespace

int main()
{
	std::printf("Running test-net-manifest...\n");
	TestManifestCompatibilityRules();
	TestMonocypherX25519AeadAndReplayWindow();
	TestManifestPortlandCheatsAndMaxWantedSerialization();
	std::printf("test-net-manifest PASS\n");
	return 0;
}
