#pragma once
#ifndef LIBERTYVR_NET_PROTOCOL_H
#define LIBERTYVR_NET_PROTOCOL_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace lcvr::net {

constexpr uint32_t kProtocolMagic = 0x4C435652u; // "LCVR"
constexpr uint16_t kProtocolVersion = 28;
constexpr uint8_t kStoryCoopMaxPlayers = 4u;
constexpr uint16_t kDefaultGamePort = 23314;
constexpr uint16_t kDefaultDiscoveryPort = 23315;
constexpr uint16_t kDefaultBrokerPort = 23316;
constexpr uint16_t kMaxSafeMtu = 1200;
constexpr uint32_t kMaxLagCompRewindMs = 250;
constexpr uint8_t kServerWorldOwnerId = 0xFAu;
constexpr uint8_t kInvalidPlayerId = 0xFFu;
constexpr uint16_t kInvalidEntityId = 0x0000u;

enum class Channel : uint8_t {
	Control = 0,      // Reliable ordered: handshake, manifest, spawn/despawn, leases, scores
	Events = 1,       // Reliable sequenced: fire, damage claims, vehicle seat claims, pickups, 3D pings
	Snapshots = 2,    // Unreliable sequenced: 20-30 Hz 6DoF VR rigs & owned active vehicles
	AmbientVoice = 3, // Unreliable sequenced: 5-10 Hz ambient ped/traffic deltas & future Opus voice
	Count = 4
};

enum class HostTier : uint8_t {
	StandaloneHeadset = 0, // Quest 2/3, Pico 4/4 Pro listen-server (2-4 players)
	DesktopPcvr = 1,       // Windows/Linux PCVR listen-server (8-16 players)
	DedicatedServer = 2    // Data-free headless libertyvr-server (16-32 players)
};

inline constexpr uint8_t MaxPlayersForTier(HostTier tier)
{
	switch(tier){
	case HostTier::StandaloneHeadset: return 4;
	case HostTier::DesktopPcvr:       return 16;
	case HostTier::DedicatedServer:   return 32;
	}
	return 4;
}

inline constexpr uint8_t RecommendedSnapshotHz(HostTier tier, uint8_t activePlayers)
{
	if(tier == HostTier::StandaloneHeadset && activePlayers >= 3)
		return 20;
	return 30;
}

inline const char *HostTierName(HostTier tier)
{
	switch(tier){
	case HostTier::StandaloneHeadset: return "standalone-headset";
	case HostTier::DesktopPcvr:       return "desktop-pcvr";
	case HostTier::DedicatedServer:   return "dedicated-server";
	}
	return "unknown";
}

// Covers missionless Free Roam / Co-op, all 8 cut 2001 GTA III GXT modes (FEN_TY0..7),
// and classic community GTA multiplayer modes.
enum class GameModeId : uint8_t {
	FreeRoamNoTraffic = 0,
	FreeRoamCoop = 1,
	FenTy0_Deathmatch = 2,
	FenTy1_DeathmatchStealth = 3,
	FenTy2_TeamDeathmatch = 4,
	FenTy3_TeamDeathmatchStealth = 5,
	FenTy4_StashTheCash = 6,
	FenTy5_CaptureTheFlag = 7,
	FenTy6_RatRace = 8,
	FenTy7_Domination = 9,
	WaveSurvival = 10,
	GtaRace = 11,
	CopsAndCrooks = 12,
	StoryCoop = 13
};

inline bool IsFreeRoamMode(GameModeId mode)
{
	return mode == GameModeId::FreeRoamCoop ||
	       mode == GameModeId::FreeRoamNoTraffic;
}

inline bool IsStoryCoopMode(GameModeId mode)
{
	return mode == GameModeId::StoryCoop;
}

inline bool IsCooperativeMode(GameModeId mode)
{
	return mode == GameModeId::FreeRoamCoop ||
	       mode == GameModeId::FreeRoamNoTraffic ||
	       mode == GameModeId::WaveSurvival ||
	       mode == GameModeId::StoryCoop;
}

inline bool IsTeamGameMode(GameModeId mode)
{
	return mode == GameModeId::FreeRoamCoop ||
	       mode == GameModeId::StoryCoop ||
	       mode == GameModeId::FenTy2_TeamDeathmatch ||
	       mode == GameModeId::FenTy3_TeamDeathmatchStealth ||
	       mode == GameModeId::FenTy5_CaptureTheFlag ||
	       mode == GameModeId::FenTy7_Domination ||
	       mode == GameModeId::WaveSurvival ||
	       mode == GameModeId::CopsAndCrooks;
}

inline bool IsStealthRadarMode(GameModeId mode)
{
	return mode == GameModeId::FenTy1_DeathmatchStealth ||
	       mode == GameModeId::FenTy3_TeamDeathmatchStealth;
}

inline bool IsObjectiveGameMode(GameModeId mode)
{
	return mode == GameModeId::FenTy4_StashTheCash ||
	       mode == GameModeId::FenTy5_CaptureTheFlag ||
	       mode == GameModeId::FenTy6_RatRace ||
	       mode == GameModeId::FenTy7_Domination ||
	       mode == GameModeId::GtaRace ||
	       mode == GameModeId::CopsAndCrooks;
}

inline bool IsPvpCombatMode(GameModeId mode)
{
	return mode == GameModeId::FenTy0_Deathmatch ||
	       mode == GameModeId::FenTy1_DeathmatchStealth ||
	       mode == GameModeId::FenTy2_TeamDeathmatch ||
	       mode == GameModeId::FenTy3_TeamDeathmatchStealth ||
	       mode == GameModeId::FenTy4_StashTheCash ||
	       mode == GameModeId::FenTy5_CaptureTheFlag ||
	       mode == GameModeId::FenTy6_RatRace ||
	       mode == GameModeId::FenTy7_Domination ||
	       mode == GameModeId::GtaRace ||
	       mode == GameModeId::CopsAndCrooks;
}

inline bool IsPvpDamageAllowed(GameModeId mode, bool coopFriendlyFire)
{
	return IsPvpCombatMode(mode) || ((IsFreeRoamMode(mode) || IsStoryCoopMode(mode)) && coopFriendlyFire);
}

inline uint8_t MaxPlayersForMode(GameModeId mode, HostTier tier)
{
	const uint8_t tierMax = MaxPlayersForTier(tier);
	if(mode == GameModeId::StoryCoop)
		return std::min<uint8_t>(tierMax, kStoryCoopMaxPlayers);
	return tierMax;
}

inline uint8_t DefaultMinPlayersForMode(GameModeId mode)
{
	if(IsCooperativeMode(mode))
		return 1u;
	if(mode == GameModeId::CopsAndCrooks)
		return 4u; // 2 Crooks (Driver + Passenger Boss) vs 2 Cops (Driver + Passenger Gunner)
	return 2u;
}

// Open-world, full-island, and compact district arenas across all 3 islands
// (Portland, Staunton Island, and Shoreside Vale).
enum class ArenaMapId : uint8_t {
	LibertyCity = 0,
	RedLight = 1,
	Chinatown = 2,
	TheTower = 3,
	TheSewer = 4,
	IndustrialPark = 5,
	TheDocks = 6,
	Staunton = 7,
	Portland = 8,
	Shoreside = 9,
	BellevillePark = 10,
	FortStaunton = 11,
	Torrington = 12,
	FrancisAirport = 13,
	CochraneDam = 14
};

constexpr ArenaMapId kMaxArenaMapId = ArenaMapId::CochraneDam;

inline bool IsCompactArena(ArenaMapId arena)
{
	return arena != ArenaMapId::LibertyCity &&
	       arena != ArenaMapId::Portland &&
	       arena != ArenaMapId::Staunton &&
	       arena != ArenaMapId::Shoreside;
}

struct ArenaBounds {
	ArenaMapId id = ArenaMapId::LibertyCity;
	const char *name = "liberty-city";
	float centerX = 892.75f;
	float centerY = -425.75f;
	float radiusMeters = 2400.0f;
	float minZ = -50.0f;
	float maxZ = 320.0f;
	bool openWorld = true;
	float streetZ = 14.8f;
	bool useBox = false;
	float minX = -2000.0f;
	float maxX = 2000.0f;
	float minY = -2000.0f;
	float maxY = 2000.0f;

	bool ContainsXY(float x, float y, float margin = 0.0f) const
	{
		if(openWorld) return true;
		if(useBox){
			return x >= (minX + margin) && x <= (maxX - margin) &&
			       y >= (minY + margin) && y <= (maxY - margin);
		}
		const float dx = x - centerX;
		const float dy = y - centerY;
		const float r = std::max(8.0f, radiusMeters - margin);
		return (dx * dx + dy * dy) <= (r * r);
	}

	float SignedDistanceToEdgeXY(float x, float y) const
	{
		if(openWorld) return 2400.0f;
		if(useBox){
			const float dxMin = x - minX;
			const float dxMax = maxX - x;
			const float dyMin = y - minY;
			const float dyMax = maxY - y;
			return std::min(std::min(dxMin, dxMax), std::min(dyMin, dyMax));
		}
		const float dx = x - centerX;
		const float dy = y - centerY;
		return radiusMeters - std::sqrt(dx * dx + dy * dy);
	}
};

inline ArenaBounds GetArenaBounds(ArenaMapId arena)
{
	switch(arena){
	case ArenaMapId::LibertyCity:
		return { arena, "liberty-city", 892.75f, -425.75f, 2400.0f, -50.0f, 320.0f, true, 14.8f, false, -2000.0f, 2000.0f, -2000.0f, 2000.0f };
	case ArenaMapId::RedLight:
		return { arena, "redlight", 892.75f, -425.75f, 185.0f, -15.0f, 95.0f, false, 14.8f };
	case ArenaMapId::Chinatown:
		return { arena, "chinatown", 995.0f, -690.0f, 180.0f, -15.0f, 95.0f, false, 14.9f };
	case ArenaMapId::TheTower:
		return { arena, "tower", 87.25f, -1548.5f, 175.0f, -15.0f, 195.0f, false, 28.3f };
	case ArenaMapId::TheSewer:
		return { arena, "sewer", -443.5f, -6.0f, 175.0f, -35.0f, 95.0f, false, 4.2f };
	case ArenaMapId::IndustrialPark:
		return { arena, "industrial", -1075.0f, -60.0f, 220.0f, -15.0f, 120.0f, false, 59.0f };
	case ArenaMapId::TheDocks:
		return { arena, "docks", 1210.0f, -855.0f, 215.0f, -15.0f, 95.0f, false, 15.0f };
	// Full-island zones use authentic axis-aligned island bounding boxes so 100% of every road,
	// beach, pier, lighthouse, stadium, runway, and dam on the island is accessible without edge rejection!
	case ArenaMapId::Staunton:
		return { arena, "staunton", 160.0f, -800.0f, 980.0f, -25.0f, 220.0f, false, 26.0f, true, -260.0f, 640.0f, -1760.0f, 260.0f };
	case ArenaMapId::Portland:
		return { arena, "portland", 1180.0f, -550.0f, 820.0f, -25.0f, 160.0f, false, 15.0f, true, 680.0f, 1880.0f, -1340.0f, 280.0f };
	case ArenaMapId::Shoreside:
		return { arena, "shoreside", -1050.0f, -260.0f, 960.0f, -25.0f, 180.0f, false, 59.0f, true, -1960.0f, -260.0f, -1200.0f, 680.0f };
	case ArenaMapId::BellevillePark:
		return { arena, "belleville-park", 38.75f, -725.375f, 200.0f, -15.0f, 150.0f, false, 22.8f };
	case ArenaMapId::FortStaunton:
		return { arena, "fort-staunton", 183.5f, -120.0f, 215.0f, -15.0f, 160.0f, false, 16.2f };
	case ArenaMapId::Torrington:
		return { arena, "torrington", 310.0f, -1123.5f, 205.0f, -15.0f, 170.0f, false, 25.9f };
	case ArenaMapId::FrancisAirport:
		return { arena, "francis-airport", -1255.0f, -610.0f, 240.0f, -15.0f, 120.0f, false, 11.2f };
	case ArenaMapId::CochraneDam:
		return { arena, "cochrane-dam", -720.0f, 180.0f, 225.0f, -15.0f, 160.0f, false, 59.0f };
	}
	return GetArenaBounds(ArenaMapId::LibertyCity);
}

enum class PacketType : uint8_t {
	ClientHello = 1,
	ServerChallenge = 2,
	ClientAuth = 3,
	ServerWelcome = 4,
	ServerReject = 5,
	Disconnect = 6,
	ServerKeepalive = 7,
	VrRigSnapshot = 10,
	VehicleSnapshot = 11,
	AmbientBatchSnapshot = 12,
	EntitySpawn = 20,
	EntityDespawn = 21,
	LeaseUpdate = 22,
	SeatClaimRequest = 23,
	SeatClaimResult = 24,
	SeatLeaveRequest = 25,
	WorldEntityDamage = 26,
	EntityInteractionEvent = 27,
	WorldEnvironmentSync = 28,
	WorldEffectEvent = 29,
	WeaponFireEvent = 30,
	DamageClaimEvent = 31,
	DamageAppliedEvent = 32,
	PlayerRespawnEvent = 33,
	MatchScoreUpdate = 34,
	Ping3dEvent = 35,
	WantedLevelUpdate = 36,
	WaveStateUpdate = 37,
	ObjectiveStateUpdate = 38,
	VoiceFrame = 39,
	DiscoveryQuery = 40,
	DiscoveryBeacon = 41,
	ProjectileEvent = 42,
	PoliceHeliUpdate = 43,
	PoliceHeliDamage = 44,
	RoomStunBindingRequest = 50,
	RoomStunBindingResponse = 51,
	RoomRegisterRequest = 52,
	RoomRegisterAck = 53,
	RoomLookupRequest = 54,
	RoomLookupResponse = 55,
	RoomPunchHint = 56,
	RoomRelayFrame = 57,
	RoomListRequest = 58,
	RoomListResponse = 59,
	// V3 Distributed Client-Authoritative World packets (Protocol v20)
	EntityTempClaim = 60,
	EntityAssignNetId = 61,
	EntityAdopt = 62,
	VehicleCustody = 63,
	VehicleSettled = 64,
	CarPromoted = 65,
	CopHandover = 66,
	PedSpeechEvent = 67,
	ResprayEvent = 68,
	PickupTakenEvent = 69,
	PlayerHealthSync = 70,
	EntityReleaseRequest = 71,
	MatchLifecycleUpdate = 72,
	TeamSelectRequest = 73,
	TeamAssignmentUpdate = 74,
	VehicleRadioSync = 75,
	VehicleBombSync = 76,
	GarageDoorSync = 77,
	CoopActivityAction = 78,
	CoopActivityUpdate = 79,
	PlayerAvatarSync = 80,
	// Phase V3-11: Story / Mission Co-op (Protocol v28)
	CoopLeadAssign = 81,
	CoopMissionStateSync = 82,
	CoopMissionBlipSync = 83,
	CoopCutsceneSync = 84,
	CoopPlayerDownedSync = 85,
	CoopObjectiveTrigger = 86,
	CoopMoneyEvent = 87,
	CoopHideoutGarageSync = 88,
	CoopSaveChunkMeta = 89,
	CoopSaveChunkData = 90,
	CoopSaveChunkAck = 91,
	VehicleNpcPassengers = 92,
	CoopScriptedCameraSync = 93,
	MapVoteUpdate = 94,
	MapVoteCast = 95
};

enum class RejectReason : uint8_t {
	None = 0,
	ProtocolMismatch = 1,
	EngineVariantMismatch = 2,
	WeaponTableMismatch = 3,
	HandlingMismatch = 4,
	UnauthorizedScripts = 5,
	LocomotionDisallowed = 6,
	ServerFull = 7,
	CryptoAuthFailed = 8,
	MalformedPacket = 9,
	InvalidPassword = 10,
	Banned = 11,
	RateLimited = 12,
	Kicked = 13,
	IdleTimeout = 14
};

inline const char *RejectReasonName(RejectReason r)
{
	switch(r){
	case RejectReason::None:                  return "NONE";
	case RejectReason::ProtocolMismatch:      return "PROTOCOL VERSION MISMATCH";
	case RejectReason::EngineVariantMismatch: return "ENGINE VARIANT MISMATCH";
	case RejectReason::WeaponTableMismatch:   return "WEAPON TABLE MISMATCH";
	case RejectReason::HandlingMismatch:      return "HANDLING MISMATCH";
	case RejectReason::UnauthorizedScripts:   return "UNAUTHORIZED SCRIPTS";
	case RejectReason::LocomotionDisallowed:  return "LOCOMOTION POLICY DISALLOWED";
	case RejectReason::ServerFull:            return "SERVER FULL";
	case RejectReason::CryptoAuthFailed:      return "CRYPTO AUTH FAILED";
	case RejectReason::MalformedPacket:       return "MALFORMED PACKET";
	case RejectReason::InvalidPassword:       return "INVALID LOBBY PASSWORD";
	case RejectReason::Banned:                return "BANNED BY SERVER";
	case RejectReason::RateLimited:           return "RATE LIMITED";
	case RejectReason::Kicked:                return "KICKED BY ADMIN";
	case RejectReason::IdleTimeout:           return "IDLE TIMEOUT";
	}
	return "REJECTED";
}

// Bounds-checked little-endian serializer using byte shifts only (zero unaligned access / UBSan-clean).
class ByteWriter {
public:
	explicit ByteWriter(size_t reserveBytes = 64)
	{
		buf_.reserve(reserveBytes);
	}

	void WriteU8(uint8_t v) { buf_.push_back(v); }
	void WriteI8(int8_t v) { buf_.push_back(static_cast<uint8_t>(v)); }

	void WriteU16(uint16_t v)
	{
		buf_.push_back(static_cast<uint8_t>(v & 0xFFu));
		buf_.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
	}

	void WriteI16(int16_t v) { WriteU16(static_cast<uint16_t>(v)); }

	void WriteU32(uint32_t v)
	{
		buf_.push_back(static_cast<uint8_t>(v & 0xFFu));
		buf_.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
		buf_.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
		buf_.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
	}

	void WriteU64(uint64_t v)
	{
		for(int i = 0; i < 8; ++i)
			buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
	}

	void WriteF32(float v)
	{
		uint32_t bits = 0;
		std::memcpy(&bits, &v, sizeof(bits));
		WriteU32(bits);
	}

	void WriteBytes(const uint8_t *data, size_t len)
	{
		if(len > 0 && data != nullptr)
			buf_.insert(buf_.end(), data, data + len);
	}

	void WriteString(const std::string &s, size_t maxLen = 64)
	{
		const size_t n = std::min(s.size(), maxLen);
		WriteU8(static_cast<uint8_t>(n));
		if(n > 0)
			WriteBytes(reinterpret_cast<const uint8_t *>(s.data()), n);
	}

	const std::vector<uint8_t> &Buffer() const { return buf_; }
	std::vector<uint8_t> TakeBuffer() { return std::move(buf_); }
	size_t Size() const { return buf_.size(); }

private:
	std::vector<uint8_t> buf_;
};

class ByteReader {
public:
	ByteReader(const uint8_t *data, size_t size) : data_(data), size_(size) {}

	bool Ok() const { return ok_; }
	size_t Remaining() const { return pos_ <= size_ ? (size_ - pos_) : 0; }
	size_t Offset() const { return pos_; }

	bool ReadU8(uint8_t &out)
	{
		if(Remaining() < 1){ ok_ = false; return false; }
		out = data_[pos_++];
		return true;
	}

	bool ReadI8(int8_t &out)
	{
		uint8_t v = 0;
		if(!ReadU8(v)) return false;
		out = static_cast<int8_t>(v);
		return true;
	}

	bool ReadU16(uint16_t &out)
	{
		if(Remaining() < 2){ ok_ = false; return false; }
		out = static_cast<uint16_t>(data_[pos_]) |
		      (static_cast<uint16_t>(data_[pos_ + 1]) << 8u);
		pos_ += 2;
		return true;
	}

	bool ReadI16(int16_t &out)
	{
		uint16_t v = 0;
		if(!ReadU16(v)) return false;
		out = static_cast<int16_t>(v);
		return true;
	}

	bool ReadU32(uint32_t &out)
	{
		if(Remaining() < 4){ ok_ = false; return false; }
		out = static_cast<uint32_t>(data_[pos_]) |
		      (static_cast<uint32_t>(data_[pos_ + 1]) << 8u) |
		      (static_cast<uint32_t>(data_[pos_ + 2]) << 16u) |
		      (static_cast<uint32_t>(data_[pos_ + 3]) << 24u);
		pos_ += 4;
		return true;
	}

	bool ReadU64(uint64_t &out)
	{
		if(Remaining() < 8){ ok_ = false; return false; }
		uint64_t v = 0;
		for(int i = 0; i < 8; ++i)
			v |= (static_cast<uint64_t>(data_[pos_ + i]) << (i * 8));
		pos_ += 8;
		out = v;
		return true;
	}

	bool ReadF32(float &out)
	{
		uint32_t bits = 0;
		if(!ReadU32(bits)) return false;
		std::memcpy(&out, &bits, sizeof(out));
		return true;
	}

	bool ReadBytes(uint8_t *out, size_t len)
	{
		if(Remaining() < len){ ok_ = false; return false; }
		if(len > 0 && out != nullptr)
			std::memcpy(out, data_ + pos_, len);
		pos_ += len;
		return true;
	}

	bool ReadString(std::string &out, size_t maxLen = 64)
	{
		uint8_t n = 0;
		if(!ReadU8(n)) return false;
		if(n > maxLen || Remaining() < n){ ok_ = false; return false; }
		out.assign(reinterpret_cast<const char *>(data_ + pos_), n);
		pos_ += n;
		return true;
	}

private:
	const uint8_t *data_ = nullptr;
	size_t size_ = 0;
	size_t pos_ = 0;
	bool ok_ = true;
};

// Competitive PvP damage, body-armour absorption & match lifecycle state.
enum class MatchPhase : uint8_t {
	FreeRoam = 0,
	Countdown = 1,
	Active = 2,
	PostMatch = 3,
	WaitingForTeams = 4
};

enum class MatchWaitReason : uint8_t {
	None = 0,
	NeedMorePlayers = 1,
	TeamsUnbalanced = 2,
	NeedCrewMembers = 3
};

struct MatchLifecycleState {
	MatchPhase phase = MatchPhase::FreeRoam;
	uint16_t roundNumber = 1;
	uint16_t remainingSec = 0;
	uint16_t killLimit = 20;
	uint16_t timeLimitSec = 300;
	uint8_t winnerIdOrTeam = kInvalidPlayerId;
	bool winnerIsTeam = false;
	uint32_t winnerScore = 0;
	MatchWaitReason waitReason = MatchWaitReason::None;
	uint8_t minPlayersRequired = 1;
	uint8_t connectedPlayers = 0;
	uint8_t team0Count = 0;
	uint8_t team1Count = 0;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(phase));
		w.WriteU16(roundNumber);
		w.WriteU16(remainingSec);
		w.WriteU16(killLimit);
		w.WriteU16(timeLimitSec);
		w.WriteU8(winnerIdOrTeam);
		w.WriteU8(winnerIsTeam ? 1u : 0u);
		w.WriteU32(winnerScore);
		w.WriteU8(static_cast<uint8_t>(waitReason));
		w.WriteU8(minPlayersRequired);
		w.WriteU8(connectedPlayers);
		w.WriteU8(team0Count);
		w.WriteU8(team1Count);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t ph = 0, teamFlag = 0;
		if(!r.ReadU8(ph) || !r.ReadU16(roundNumber) || !r.ReadU16(remainingSec) ||
		   !r.ReadU16(killLimit) || !r.ReadU16(timeLimitSec) ||
		   !r.ReadU8(winnerIdOrTeam) || !r.ReadU8(teamFlag) || !r.ReadU32(winnerScore))
			return false;
		phase = static_cast<MatchPhase>(ph <= 4u ? ph : 3u);
		winnerIsTeam = (teamFlag != 0u);
		if(r.Remaining() >= 5u){
			uint8_t wr = 0;
			if(!r.ReadU8(wr) || !r.ReadU8(minPlayersRequired) || !r.ReadU8(connectedPlayers) ||
			   !r.ReadU8(team0Count) || !r.ReadU8(team1Count))
				return false;
			waitReason = static_cast<MatchWaitReason>(wr <= 3u ? wr : 0u);
		}else{
			waitReason = MatchWaitReason::None;
			minPlayersRequired = 1u;
			connectedPlayers = 0u;
			team0Count = 0u;
			team1Count = 0u;
		}
		return true;
	}
};

struct MapVoteCandidate {
	GameModeId mode = GameModeId::FenTy0_Deathmatch;
	ArenaMapId arena = ArenaMapId::Portland;
	uint8_t votes = 0;
};

struct MapVoteState {
	static constexpr uint8_t kMaxOptions = 3u;
	bool active = false;
	uint8_t optionCount = 0;
	std::array<MapVoteCandidate, kMaxOptions> options{};
	uint8_t winningIndex = 0;
	bool appliedRotation = false;
	GameModeId appliedMode = GameModeId::FenTy0_Deathmatch;
	ArenaMapId appliedArena = ArenaMapId::Portland;

	void Encode(ByteWriter &w) const
	{
		const uint8_t flags = static_cast<uint8_t>((active ? 1u : 0u) | (appliedRotation ? 2u : 0u));
		const uint8_t cnt = std::min<uint8_t>(optionCount, kMaxOptions);
		w.WriteU8(flags);
		w.WriteU8(cnt);
		w.WriteU8(winningIndex < cnt ? winningIndex : 0u);
		w.WriteU8(static_cast<uint8_t>(appliedMode));
		w.WriteU8(static_cast<uint8_t>(appliedArena));
		for(uint8_t i = 0; i < cnt; ++i){
			w.WriteU8(static_cast<uint8_t>(options[i].mode));
			w.WriteU8(static_cast<uint8_t>(options[i].arena));
			w.WriteU8(options[i].votes);
		}
	}

	bool Decode(ByteReader &r)
	{
		uint8_t flags = 0, cnt = 0, winIdx = 0, appMode = 0, appArena = 0;
		if(!r.ReadU8(flags) || !r.ReadU8(cnt) || !r.ReadU8(winIdx) ||
		   !r.ReadU8(appMode) || !r.ReadU8(appArena))
			return false;
		if(cnt > kMaxOptions)
			return false;
		active = (flags & 1u) != 0u;
		appliedRotation = (flags & 2u) != 0u;
		optionCount = cnt;
		winningIndex = (cnt > 0u && winIdx < cnt) ? winIdx : 0u;
		appliedMode = (appMode <= static_cast<uint8_t>(GameModeId::StoryCoop))
			? static_cast<GameModeId>(appMode) : GameModeId::FenTy0_Deathmatch;
		appliedArena = (appArena <= static_cast<uint8_t>(kMaxArenaMapId))
			? static_cast<ArenaMapId>(appArena) : ArenaMapId::Portland;
		for(uint8_t i = 0; i < cnt; ++i){
			uint8_t m = 0, a = 0, v = 0;
			if(!r.ReadU8(m) || !r.ReadU8(a) || !r.ReadU8(v))
				return false;
			options[i].mode = (m <= static_cast<uint8_t>(GameModeId::StoryCoop))
				? static_cast<GameModeId>(m) : GameModeId::FenTy0_Deathmatch;
			options[i].arena = (a <= static_cast<uint8_t>(kMaxArenaMapId))
				? static_cast<ArenaMapId>(a) : ArenaMapId::Portland;
			options[i].votes = v;
		}
		return true;
	}
};

inline MapVoteState BuildPostMatchVoteCandidates(GameModeId curMode, ArenaMapId curArena, uint32_t seed)
{
	static constexpr ArenaMapId kCompactArenas[] = {
		ArenaMapId::RedLight, ArenaMapId::Chinatown, ArenaMapId::TheDocks,
		ArenaMapId::BellevillePark, ArenaMapId::FortStaunton, ArenaMapId::Torrington,
		ArenaMapId::FrancisAirport, ArenaMapId::CochraneDam
	};
	static constexpr ArenaMapId kIslandArenas[] = {
		ArenaMapId::Portland, ArenaMapId::Staunton, ArenaMapId::Shoreside
	};
	static constexpr GameModeId kPvpPool[] = {
		GameModeId::FenTy0_Deathmatch,
		GameModeId::FenTy2_TeamDeathmatch,
		GameModeId::FenTy4_StashTheCash,
		GameModeId::FenTy5_CaptureTheFlag,
		GameModeId::FenTy6_RatRace,
		GameModeId::FenTy7_Domination,
		GameModeId::GtaRace
	};
	auto pickArenaForMode = [&](GameModeId m, uint32_t s, ArenaMapId avoid) -> ArenaMapId {
		if(m == GameModeId::GtaRace || m == GameModeId::CopsAndCrooks){
			for(size_t i = 0; i < 3u; ++i){
				const ArenaMapId a = kIslandArenas[(s + i) % 3u];
				if(a != avoid) return a;
			}
			return kIslandArenas[0];
		}
		for(size_t i = 0; i < 8u; ++i){
			const ArenaMapId a = kCompactArenas[(s + i) % 8u];
			if(a != avoid) return a;
		}
		return kCompactArenas[0];
	};

	MapVoteState st{};
	st.active = true;
	st.optionCount = 3u;
	// Slot 0: Same mode on a fresh arena
	st.options[0] = { curMode, pickArenaForMode(curMode, seed, curArena), 0u };
	// Slot 1 & 2: Distinct PvP/Objective modes with matching arenas
	GameModeId m1 = curMode;
	for(size_t i = 0; i < 7u; ++i){
		const GameModeId cand = kPvpPool[(seed + 1u + i) % 7u];
		if(cand != curMode){ m1 = cand; break; }
	}
	st.options[1] = { m1, pickArenaForMode(m1, seed + 3u, st.options[0].arena), 0u };
	GameModeId m2 = curMode;
	for(size_t i = 0; i < 7u; ++i){
		const GameModeId cand = kPvpPool[(seed + 4u + i) % 7u];
		if(cand != curMode && cand != m1){ m2 = cand; break; }
	}
	st.options[2] = { m2, pickArenaForMode(m2, seed + 5u, st.options[1].arena), 0u };
	return st;
}

// Authentic GTA III PvP weapon base damage (precision firearm headshots deal 100 dmg).
inline uint8_t PvpWeaponBaseDamage(uint8_t weaponType, bool headshot)
{
	if(headshot && weaponType >= 2u && weaponType <= 7u)
		return 100u;
	switch(weaponType){
	case 0u: return 15u; // Unarmed
	case 1u: return 28u; // Baseball Bat
	case 2u: return 25u; // Colt 45
	case 3u: return 20u; // Uzi
	case 4u: return 75u; // Shotgun
	case 5u: return 35u; // AK-47
	case 6u: return 45u; // M16
	case 7u: return 100u; // Sniper Rifle
	case 8u: return 100u; // RPG
	case 9u: return 18u; // Flamethrower tick
	default: return 30u;
	}
}

// Applies GTA III body-armour absorption (body hits drain armour first; firearm headshots bypass armour).
inline uint8_t ApplyPvpDamageWithArmour(uint8_t &health, uint8_t &armour, uint8_t rawDamage, bool headshot)
{
	uint8_t remainingDmg = rawDamage;
	if(!headshot && armour > 0u){
		const uint8_t absorbed = armour < remainingDmg ? armour : remainingDmg;
		armour = static_cast<uint8_t>(armour - absorbed);
		remainingDmg = static_cast<uint8_t>(remainingDmg - absorbed);
	}
	if(remainingDmg >= health)
		health = 0u;
	else
		health = static_cast<uint8_t>(health - remainingDmg);
	return rawDamage;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_PROTOCOL_H
