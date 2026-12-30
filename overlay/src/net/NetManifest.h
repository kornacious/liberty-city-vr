#pragma once
#ifndef LIBERTYVR_NET_MANIFEST_H
#define LIBERTYVR_NET_MANIFEST_H

#include "NetCoopDifficulty.h"
#include "NetProtocol.h"
#include "monocypher.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lcvr::net {

enum class EngineVariant : uint8_t {
	Classic = 0,
	Upstate = 1
};

enum class WeaponTableVariant : uint8_t {
	StockGta3 = 0,
	TriPack3 = 1
};

// Visual model pack installed locally. Intentionally allowed to differ across clients
// in the same lobby because Semantic 6DoF VR Rig targets solve VrBodyIK locally.
enum class AssetPackVariant : uint8_t {
	PcClassicRigid = 0,
	OriginalXboxSkinned = 1
};

enum class TrafficDensityMode : uint8_t {
	Off = 0,
	Low = 1,
	Normal = 2
};

enum class WantedPolicy : uint8_t {
	Disabled = 0,
	PerPlayer = 1,
	SharedCoop = 2
};

enum class LocomotionPolicy : uint8_t {
	UnrestrictedDash = 0, // Free Roam / Co-op: teleport allowed, shown to peers as smooth dash
	PvpCooldownDash = 1,  // PvP opt-in: teleport allowed with cooldown dash trail
	SmoothOnly = 2        // Strict PvP: smooth locomotion required
};

enum class RaceVehicleClass : uint8_t {
	Sports = 0,  // Banshee
	Muscle = 1,  // Stallion
	Mafia = 2,   // Mafia Sentinel
	Super = 3,   // Cheetah
	Offroad = 4, // Patriot
	Chaos = 5    // Rhino Tank
};

constexpr uint8_t kRaceVehicleClassCount = 6u;

inline const char *RaceVehicleClassName(RaceVehicleClass cls)
{
	switch(cls){
	case RaceVehicleClass::Sports:  return "SPORTS (BANSHEE)";
	case RaceVehicleClass::Muscle:  return "MUSCLE (STALLION)";
	case RaceVehicleClass::Mafia:   return "MAFIA (SENTINEL)";
	case RaceVehicleClass::Super:   return "SUPER (CHEETAH)";
	case RaceVehicleClass::Offroad: return "OFFROAD (PATRIOT)";
	case RaceVehicleClass::Chaos:   return "CHAOS (RHINO)";
	}
	return "SPORTS (BANSHEE)";
}

inline const char *RaceVehicleShortName(RaceVehicleClass cls)
{
	switch(cls){
	case RaceVehicleClass::Sports:  return "BANSHEE";
	case RaceVehicleClass::Muscle:  return "STALLION";
	case RaceVehicleClass::Mafia:   return "SENTINEL";
	case RaceVehicleClass::Super:   return "CHEETAH";
	case RaceVehicleClass::Offroad: return "PATRIOT";
	case RaceVehicleClass::Chaos:   return "RHINO";
	}
	return "BANSHEE";
}

inline uint16_t DefaultObjectiveTargetForMode(GameModeId mode)
{
	switch(mode){
	case GameModeId::FenTy4_StashTheCash:     return 2500u; // $2500
	case GameModeId::FenTy5_CaptureTheFlag:   return 3u;    // 3 captures
	case GameModeId::FenTy6_RatRace:          return 60u;   // 60 seconds
	case GameModeId::FenTy7_Domination:       return 1800u; // 1800 pts
	case GameModeId::GtaRace:                 return 2u;    // 2 laps
	default:                                  return 0u;
	}
}

struct SessionManifest {
	uint16_t protocolVersion = kProtocolVersion;
	EngineVariant engine = EngineVariant::Classic;
	WeaponTableVariant weapons = WeaponTableVariant::StockGta3;
	AssetPackVariant assetPack = AssetPackVariant::PcClassicRigid;
	uint32_t handlingHash = 0x47544133u; // Default stock handling fingerprint
	uint32_t allowedScriptManifestHash = 0; // 0 = no arbitrary client CLEO/Lua gameplay mods
	TrafficDensityMode traffic = TrafficDensityMode::Normal;
	WantedPolicy wanted = WantedPolicy::PerPlayer;
	LocomotionPolicy locomotion = LocomotionPolicy::UnrestrictedDash;
	HostTier hostTier = HostTier::DedicatedServer;
	GameModeId mode = GameModeId::FreeRoamCoop;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	uint8_t maxPlayers = 16;
	bool clientRequiresTeleportOnly = false;
	bool allowCheats = false;
	uint8_t maxWantedStars = 6; // Valid range 1..6 when wanted != Disabled
	bool highStarEvasionDecay = false; // Default false = authentic GTA III 1*-only decay
	bool unlockAllIslands = true; // Default true = repair Callahan Bridge, open Porter Tunnel & Shoreside Lift Bridge
	bool friendlyFire = false; // Optional PvP / friendly fire inside Co-op Sandbox
	bool requireStrictEvenTeams = false; // Default false = balanced within 1 (|T0-T1|<=1); true = exact T0==T1
	uint8_t minPlayersToStart = 1; // Minimum players required before competitive/objective match starts (1..32)
	uint8_t matchTargetRounds = 6; // Target rounds for round-based modes like Cops 'n' Crooks (1..20; ties trigger bonus round)
	uint16_t matchKillLimit = 20;  // Kill target for Deathmatch / Team Deathmatch (5..100)
	uint16_t matchTimeLimitSec = 300; // Match/round time limit in seconds (60..1800)
	uint16_t objectiveTargetValue = 0; // 0 = mode smart default; else Stash $, CTF caps, Rat sec, Dom pts, Race laps
	RaceVehicleClass raceVehicleClass = RaceVehicleClass::Sports;
	// Phase V3-11: Story / Mission Co-op settings (Protocol v28)
	CoopDifficultyPreset coopDifficulty = CoopDifficultyPreset::CoopBalanced;
	uint8_t coopSharedLives = 3; // 0..10 shared mission lives before spectate/team-wipe
	uint64_t coopCampaignId = 0; // Campaign identifier for synced Co-op save mirroring

	void Serialize(ByteWriter &w) const
	{
		w.WriteU16(protocolVersion);
		w.WriteU8(static_cast<uint8_t>(engine));
		w.WriteU8(static_cast<uint8_t>(weapons));
		w.WriteU8(static_cast<uint8_t>(assetPack));
		w.WriteU32(handlingHash);
		w.WriteU32(allowedScriptManifestHash);
		w.WriteU8(static_cast<uint8_t>(traffic));
		w.WriteU8(static_cast<uint8_t>(wanted));
		w.WriteU8(static_cast<uint8_t>(locomotion));
		w.WriteU8(static_cast<uint8_t>(hostTier));
		w.WriteU8(static_cast<uint8_t>(mode));
		w.WriteU8(static_cast<uint8_t>(arena));
		w.WriteU8(maxPlayers);
		w.WriteU8(clientRequiresTeleportOnly ? 1u : 0u);
		w.WriteU8(allowCheats ? 1u : 0u);
		w.WriteU8(maxWantedStars);
		w.WriteU8(highStarEvasionDecay ? 1u : 0u);
		w.WriteU8(static_cast<uint8_t>((unlockAllIslands ? 1u : 0u) |
		                               (friendlyFire ? 2u : 0u) |
		                               (requireStrictEvenTeams ? 4u : 0u)));
		w.WriteU8(static_cast<uint8_t>(std::clamp<uint8_t>(minPlayersToStart, 1u, 32u)));
		w.WriteU8(static_cast<uint8_t>(std::clamp<uint8_t>(matchTargetRounds, 1u, 20u)));
		w.WriteU16(static_cast<uint16_t>(std::clamp<uint16_t>(matchKillLimit, 5u, 100u)));
		w.WriteU16(static_cast<uint16_t>(std::clamp<uint16_t>(matchTimeLimitSec, 0u, 1800u)));
		w.WriteU16(objectiveTargetValue);
		w.WriteU8(static_cast<uint8_t>(std::min<uint8_t>(static_cast<uint8_t>(raceVehicleClass), kRaceVehicleClassCount - 1u)));
		w.WriteU8(static_cast<uint8_t>(ClampCoopDifficultyPreset(static_cast<uint8_t>(coopDifficulty))));
		w.WriteU8(static_cast<uint8_t>(std::clamp<uint8_t>(coopSharedLives, 0u, 10u)));
		w.WriteU64(coopCampaignId);
	}

	bool Deserialize(ByteReader &r)
	{
		uint8_t eng = 0, wep = 0, asset = 0, traf = 0, want = 0, loco = 0;
		uint8_t tier = 0, gm = 0, ar = 0, tpOnly = 0, cheats = 0, maxStars = 0, highDecay = 0, flags = 1, minP = 1, tgtR = 6;
		uint16_t killLim = 20, timeLimSec = 300, objTgt = 0;
		uint8_t raceCls = 0;
		uint8_t coopDiff = static_cast<uint8_t>(CoopDifficultyPreset::CoopBalanced);
		uint8_t coopLives = 3u;
		uint64_t campId = 0u;
		if(!r.ReadU16(protocolVersion) ||
		   !r.ReadU8(eng) || !r.ReadU8(wep) || !r.ReadU8(asset) ||
		   !r.ReadU32(handlingHash) || !r.ReadU32(allowedScriptManifestHash) ||
		   !r.ReadU8(traf) || !r.ReadU8(want) || !r.ReadU8(loco) ||
		   !r.ReadU8(tier) || !r.ReadU8(gm) || !r.ReadU8(ar) ||
		   !r.ReadU8(maxPlayers) || !r.ReadU8(tpOnly) ||
		   !r.ReadU8(cheats) || !r.ReadU8(maxStars) || !r.ReadU8(highDecay) ||
		   !r.ReadU8(flags))
			return false;
		if(r.Remaining() >= 1u){
			if(!r.ReadU8(minP))
				return false;
		}
		if(r.Remaining() >= 1u){
			if(!r.ReadU8(tgtR))
				return false;
		}
		if(r.Remaining() >= 7u){
			if(!r.ReadU16(killLim) || !r.ReadU16(timeLimSec) || !r.ReadU16(objTgt) || !r.ReadU8(raceCls))
				return false;
		}
		if(r.Remaining() >= 10u){
			if(!r.ReadU8(coopDiff) || !r.ReadU8(coopLives) || !r.ReadU64(campId))
				return false;
		}
		if(eng > static_cast<uint8_t>(EngineVariant::Upstate) ||
		   wep > static_cast<uint8_t>(WeaponTableVariant::TriPack3) ||
		   asset > static_cast<uint8_t>(AssetPackVariant::OriginalXboxSkinned) ||
		   traf > static_cast<uint8_t>(TrafficDensityMode::Normal) ||
		   want > static_cast<uint8_t>(WantedPolicy::SharedCoop) ||
		   loco > static_cast<uint8_t>(LocomotionPolicy::SmoothOnly) ||
		   tier > static_cast<uint8_t>(HostTier::DedicatedServer) ||
		   gm > static_cast<uint8_t>(GameModeId::StoryCoop) ||
		   ar > static_cast<uint8_t>(kMaxArenaMapId) ||
		   maxStars < 1u || maxStars > 6u)
			return false;
		engine = static_cast<EngineVariant>(eng);
		weapons = static_cast<WeaponTableVariant>(wep);
		assetPack = static_cast<AssetPackVariant>(asset);
		traffic = static_cast<TrafficDensityMode>(traf);
		wanted = static_cast<WantedPolicy>(want);
		locomotion = static_cast<LocomotionPolicy>(loco);
		hostTier = static_cast<HostTier>(tier);
		mode = static_cast<GameModeId>(gm);
		arena = static_cast<ArenaMapId>(ar);
		clientRequiresTeleportOnly = (tpOnly != 0);
		allowCheats = (cheats != 0);
		maxWantedStars = maxStars;
		highStarEvasionDecay = (highDecay != 0);
		unlockAllIslands = (flags & 1u) != 0u;
		friendlyFire = (flags & 2u) != 0u;
		requireStrictEvenTeams = (flags & 4u) != 0u;
		minPlayersToStart = static_cast<uint8_t>(std::clamp<uint8_t>(minP, 1u, 32u));
		matchTargetRounds = static_cast<uint8_t>(std::clamp<uint8_t>(tgtR, 1u, 20u));
		matchKillLimit = static_cast<uint16_t>(std::clamp<uint16_t>(killLim, 5u, 100u));
		matchTimeLimitSec = static_cast<uint16_t>(std::clamp<uint16_t>(timeLimSec, 0u, 1800u));
		objectiveTargetValue = objTgt;
		raceVehicleClass = static_cast<RaceVehicleClass>(std::min<uint8_t>(raceCls, kRaceVehicleClassCount - 1u));
		coopDifficulty = ClampCoopDifficultyPreset(coopDiff);
		coopSharedLives = static_cast<uint8_t>(std::clamp<uint8_t>(coopLives, 0u, 10u));
		coopCampaignId = campId;
		return true;
	}
};

struct ManifestVerdict {
	bool compatible = false;
	RejectReason reason = RejectReason::None;
};

// Enforces world/gameplay parity (engine, weapon table, handling, script manifest, locomotion)
// while intentionally allowing heterogeneous PC Classic vs Original Xbox asset packs and host tiers.
inline ManifestVerdict ValidateClientCompatibility(const SessionManifest &server,
                                                   const SessionManifest &client)
{
	if(client.protocolVersion != server.protocolVersion)
		return { false, RejectReason::ProtocolMismatch };
	if(client.engine != server.engine)
		return { false, RejectReason::EngineVariantMismatch };
	if(client.weapons != server.weapons)
		return { false, RejectReason::WeaponTableMismatch };
	if(client.handlingHash != server.handlingHash)
		return { false, RejectReason::HandlingMismatch };
	if(client.allowedScriptManifestHash != server.allowedScriptManifestHash)
		return { false, RejectReason::UnauthorizedScripts };
	if(server.locomotion == LocomotionPolicy::SmoothOnly && client.clientRequiresTeleportOnly)
		return { false, RejectReason::LocomotionDisallowed };
	return { true, RejectReason::None };
}

// 64-packet sliding-window anti-replay filter (RFC 6479 style).
class ReplayWindow64 {
public:
	void Reset()
	{
		initialized_ = false;
		highestSeq_ = 0;
		bitmap_ = 0;
	}

	bool CheckAndAccept(uint64_t seq)
	{
		if(!initialized_){
			initialized_ = true;
			highestSeq_ = seq;
			bitmap_ = 1ull;
			return true;
		}
		if(seq > highestSeq_){
			const uint64_t shift = seq - highestSeq_;
			if(shift >= 64u)
				bitmap_ = 1ull;
			else
				bitmap_ = (bitmap_ << shift) | 1ull;
			highestSeq_ = seq;
			return true;
		}
		const uint64_t delta = highestSeq_ - seq;
		if(delta >= 64u)
			return false; // Too old
		const uint64_t bit = 1ull << delta;
		if((bitmap_ & bit) != 0ull)
			return false; // Duplicate replay
		bitmap_ |= bit;
		return true;
	}

	uint64_t HighestAccepted() const { return highestSeq_; }

private:
	bool initialized_ = false;
	uint64_t highestSeq_ = 0;
	uint64_t bitmap_ = 0;
};

// Monocypher X25519 + BLAKE2b KDF + RFC 8439 IETF ChaCha20-Poly1305 AEAD envelope.
// Packet format: [8-byte LE sequence][16-byte Poly1305 MAC][ciphertext...].
class NetSessionCrypto {
public:
	static constexpr size_t kKeyBytes = 32;
	static constexpr size_t kNonceBytes = 16;
	static constexpr size_t kMacBytes = 16;
	static constexpr size_t kEnvelopeOverhead = 8 + kMacBytes;
	static constexpr size_t kMaxChannels = static_cast<size_t>(Channel::Count);

	NetSessionCrypto() = default;
	~NetSessionCrypto() { Wipe(); }

	NetSessionCrypto(const NetSessionCrypto &) = delete;
	NetSessionCrypto &operator=(const NetSessionCrypto &) = delete;

	void Wipe()
	{
		crypto_wipe(secretKey_.data(), secretKey_.size());
		crypto_wipe(txKey_.data(), txKey_.size());
		crypto_wipe(rxKey_.data(), rxKey_.size());
		crypto_wipe(txSalt_.data(), txSalt_.size());
		crypto_wipe(rxSalt_.data(), rxSalt_.size());
		ready_ = false;
		txSeq_.fill(0);
		for(auto &rw : rxReplay_)
			rw.Reset();
	}

	// Deterministic seed injection allows reproducible host tests while runtime uses OS CSPRNG.
	void GenerateKeyPairFromSeed(const uint8_t seed32[32])
	{
		std::memcpy(secretKey_.data(), seed32, 32);
		crypto_x25519_public_key(publicKey_.data(), secretKey_.data());
		hasKeyPair_ = true;
	}

	const std::array<uint8_t, 32> &PublicKey() const { return publicKey_; }
	bool IsReady() const { return ready_; }

	// Derives directional AEAD keys + 4-byte RFC 8439 IV salts bound to both public keys & nonces.
	bool DeriveSessionKeys(bool isServer,
	                       const uint8_t peerPublicKey[32],
	                       const uint8_t clientNonce[16],
	                       const uint8_t serverNonce[16])
	{
		if(!hasKeyPair_)
			return false;
		uint8_t rawShared[32]{};
		crypto_x25519(rawShared, secretKey_.data(), peerPublicKey);

		// Reject all-zero low-order Curve25519 shared secret.
		uint8_t acc = 0;
		for(uint8_t b : rawShared) acc |= b;
		if(acc == 0){
			crypto_wipe(rawShared, sizeof(rawShared));
			return false;
		}

		// Canonical transcript order: clientPub || serverPub || clientNonce || serverNonce
		const uint8_t *clientPub = isServer ? peerPublicKey : publicKey_.data();
		const uint8_t *serverPub = isServer ? publicKey_.data() : peerPublicKey;

		auto deriveDir = [&](const char *label, uint8_t outKey[32], uint8_t outSalt[4]) {
			uint8_t digest[36]{};
			crypto_blake2b_ctx ctx;
			crypto_blake2b_keyed_init(&ctx, sizeof(digest), rawShared, sizeof(rawShared));
			crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(label), std::strlen(label));
			crypto_blake2b_update(&ctx, clientPub, 32);
			crypto_blake2b_update(&ctx, serverPub, 32);
			crypto_blake2b_update(&ctx, clientNonce, 16);
			crypto_blake2b_update(&ctx, serverNonce, 16);
			crypto_blake2b_final(&ctx, digest);
			std::memcpy(outKey, digest, 32);
			std::memcpy(outSalt, digest + 32, 4);
			crypto_wipe(digest, sizeof(digest));
		};

		if(isServer){
			deriveDir("LCVR-S2C-V1", txKey_.data(), txSalt_.data());
			deriveDir("LCVR-C2S-V1", rxKey_.data(), rxSalt_.data());
		}else{
			deriveDir("LCVR-C2S-V1", txKey_.data(), txSalt_.data());
			deriveDir("LCVR-S2C-V1", rxKey_.data(), rxSalt_.data());
		}
		crypto_wipe(rawShared, sizeof(rawShared));
		txSeq_.fill(1);
		for(auto &rw : rxReplay_)
			rw.Reset();
		ready_ = true;
		return true;
	}

	bool SealPacket(const uint8_t *plain, size_t plainLen,
	                uint8_t channelTag, std::vector<uint8_t> &outEnvelope)
	{
		if(!ready_ || channelTag >= kMaxChannels)
			return false;
		const uint64_t seq = txSeq_[channelTag]++;
		uint8_t nonce12[12]{};
		BuildIetfNonce(txSalt_.data(), channelTag, seq, nonce12);

		uint8_t ad[9]{};
		ad[0] = channelTag;
		WriteLe64(ad + 1, seq);

		outEnvelope.resize(kEnvelopeOverhead + plainLen);
		WriteLe64(outEnvelope.data(), seq);

		crypto_aead_ctx ctx;
		crypto_aead_init_ietf(&ctx, txKey_.data(), nonce12);
		crypto_aead_write(&ctx,
		                  plainLen > 0 ? (outEnvelope.data() + kEnvelopeOverhead) : nullptr,
		                  outEnvelope.data() + 8,
		                  ad, sizeof(ad),
		                  plain, plainLen);
		crypto_wipe(&ctx, sizeof(ctx));
		return true;
	}

	bool OpenPacket(const uint8_t *envelope, size_t envelopeLen,
	                uint8_t channelTag, std::vector<uint8_t> &outPlain)
	{
		if(!ready_ || channelTag >= kMaxChannels || envelope == nullptr || envelopeLen < kEnvelopeOverhead)
			return false;

		const uint64_t seq = ReadLe64(envelope);
		if(seq == 0)
			return false;

		uint8_t nonce12[12]{};
		BuildIetfNonce(rxSalt_.data(), channelTag, seq, nonce12);

		uint8_t ad[9]{};
		ad[0] = channelTag;
		WriteLe64(ad + 1, seq);

		const size_t plainLen = envelopeLen - kEnvelopeOverhead;
		std::vector<uint8_t> decrypted(plainLen);
		crypto_aead_ctx ctx;
		crypto_aead_init_ietf(&ctx, rxKey_.data(), nonce12);
		const int status = crypto_aead_read(
			&ctx,
			plainLen > 0 ? decrypted.data() : nullptr,
			envelope + 8,
			ad, sizeof(ad),
			plainLen > 0 ? (envelope + kEnvelopeOverhead) : nullptr,
			plainLen);
		crypto_wipe(&ctx, sizeof(ctx));
		if(status != 0)
			return false;

		// Only update per-channel anti-replay window after Poly1305 authentication passes!
		if(!rxReplay_[channelTag].CheckAndAccept(seq))
			return false;

		outPlain = std::move(decrypted);
		return true;
	}

private:
	static void WriteLe64(uint8_t out[8], uint64_t v)
	{
		for(int i = 0; i < 8; ++i)
			out[i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFu);
	}

	static uint64_t ReadLe64(const uint8_t in[8])
	{
		uint64_t v = 0;
		for(int i = 0; i < 8; ++i)
			v |= (static_cast<uint64_t>(in[i]) << (i * 8));
		return v;
	}

	// Domain-separates each ENet channel's 96-bit RFC 8439 nonce subspace by XORing
	// channelTag into salt[3], guaranteeing unique (key, nonce) pairs with per-channel sequences.
	static void BuildIetfNonce(const uint8_t salt[4], uint8_t channelTag, uint64_t seq, uint8_t out12[12])
	{
		std::memcpy(out12, salt, 4);
		out12[3] ^= channelTag;
		WriteLe64(out12 + 4, seq);
	}

	bool hasKeyPair_ = false;
	bool ready_ = false;
	std::array<uint8_t, 32> secretKey_{};
	std::array<uint8_t, 32> publicKey_{};
	std::array<uint8_t, 32> txKey_{};
	std::array<uint8_t, 32> rxKey_{};
	std::array<uint8_t, 4> txSalt_{};
	std::array<uint8_t, 4> rxSalt_{};
	std::array<uint64_t, kMaxChannels> txSeq_{};
	std::array<ReplayWindow64, kMaxChannels> rxReplay_{};
};

// Computes a non-zero 64-bit BLAKE2b fingerprint of a server's 32-byte X25519 public key
// for TOFU (Trust-On-First-Use) server identity pinning before ClientAuth / lobby passwords are sent.
inline uint64_t ComputeServerKeyFingerprint(const uint8_t pubKey[32])
{
	if(pubKey == nullptr)
		return 0u;
	static constexpr char kTag[] = "LCVR-SRVKEY-FP1";
	uint8_t digest[8]{};
	crypto_blake2b_ctx ctx;
	crypto_blake2b_init(&ctx, sizeof(digest));
	crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(kTag), sizeof(kTag) - 1u);
	crypto_blake2b_update(&ctx, pubKey, 32u);
	crypto_blake2b_final(&ctx, digest);
	uint64_t fp = 0u;
	for(int i = 0; i < 8; ++i)
		fp |= (static_cast<uint64_t>(digest[i]) << (i * 8));
	return (fp == 0u) ? 1u : fp;
}

inline uint64_t ComputeServerKeyFingerprint(const std::array<uint8_t, 32> &pubKey)
{
	return ComputeServerKeyFingerprint(pubKey.data());
}

inline std::string FormatKeyFingerprintHex(uint64_t fp)
{
	if(fp == 0u)
		return std::string{};
	char buf[20]{};
	std::snprintf(buf, sizeof(buf), "%016llX", static_cast<unsigned long long>(fp));
	return std::string(buf);
}

inline uint64_t ParseKeyFingerprintHex(const std::string &hex)
{
	if(hex.empty() || hex.size() > 16u)
		return 0u;
	uint64_t out = 0u;
	for(char c : hex){
		uint8_t nib = 0u;
		if(c >= '0' && c <= '9') nib = static_cast<uint8_t>(c - '0');
		else if(c >= 'A' && c <= 'F') nib = static_cast<uint8_t>(10 + (c - 'A'));
		else if(c >= 'a' && c <= 'f') nib = static_cast<uint8_t>(10 + (c - 'a'));
		else return 0u;
		out = (out << 4) | nib;
	}
	return out;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_MANIFEST_H
