#pragma once
#ifndef LIBERTYVR_NET_COOP_ACTIVITIES_H
#define LIBERTYVR_NET_COOP_ACTIVITIES_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace lcvr::net {

enum class CoopActivityKind : uint8_t {
	None = 0,
	Rampage = 1,
	Vigilante = 2,
	Paramedic = 3,
	Firefighter = 4,
	Taxi = 5
};

inline const char *CoopActivityName(CoopActivityKind kind)
{
	switch(kind){
	case CoopActivityKind::None:        return "NONE";
	case CoopActivityKind::Rampage:     return "CO-OP RAMPAGE";
	case CoopActivityKind::Vigilante:   return "CO-OP VIGILANTE";
	case CoopActivityKind::Paramedic:   return "CO-OP PARAMEDIC";
	case CoopActivityKind::Firefighter: return "CO-OP FIREFIGHTER";
	case CoopActivityKind::Taxi:        return "CO-OP TAXI";
	}
	return "NONE";
}

struct CoopActivityPlayerInput {
	uint8_t playerId = kInvalidPlayerId;
	Vec3 position{};
	bool alive = true;
	bool inVehicle = false;
	float speedMps = 0.0f;
};

struct CoopActivityState {
	CoopActivityKind kind = CoopActivityKind::None;
	bool active = false;
	bool completed = false;
	bool failed = false;
	uint8_t level = 1;
	uint16_t progress = 0;
	uint16_t target = 1;
	uint16_t remainingSec = 0;
	uint32_t totalRewardCash = 0;
	Vec3 targetPos{};
	Vec3 dropoffPos{};
	bool carryingTarget = false;
	uint8_t carrierPlayerId = kInvalidPlayerId;
	uint8_t starterPlayerId = kInvalidPlayerId;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(kind));
		const uint8_t flags =
			(active ? 1u : 0u) |
			(completed ? 2u : 0u) |
			(failed ? 4u : 0u) |
			(carryingTarget ? 8u : 0u);
		w.WriteU8(flags);
		w.WriteU8(level);
		w.WriteU16(progress);
		w.WriteU16(target);
		w.WriteU16(remainingSec);
		w.WriteU32(totalRewardCash);
		w.WriteF32(targetPos.x);
		w.WriteF32(targetPos.y);
		w.WriteF32(targetPos.z);
		w.WriteF32(dropoffPos.x);
		w.WriteF32(dropoffPos.y);
		w.WriteF32(dropoffPos.z);
		w.WriteU8(carrierPlayerId);
		w.WriteU8(starterPlayerId);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t kindRaw = 0, flags = 0;
		if(!r.ReadU8(kindRaw) || !r.ReadU8(flags) || !r.ReadU8(level) ||
		   !r.ReadU16(progress) || !r.ReadU16(target) || !r.ReadU16(remainingSec) ||
		   !r.ReadU32(totalRewardCash) ||
		   !r.ReadF32(targetPos.x) || !r.ReadF32(targetPos.y) || !r.ReadF32(targetPos.z) ||
		   !r.ReadF32(dropoffPos.x) || !r.ReadF32(dropoffPos.y) || !r.ReadF32(dropoffPos.z) ||
		   !r.ReadU8(carrierPlayerId) || !r.ReadU8(starterPlayerId))
			return false;
		if(kindRaw > static_cast<uint8_t>(CoopActivityKind::Taxi))
			return false;
		kind = static_cast<CoopActivityKind>(kindRaw);
		active = (flags & 1u) != 0u;
		completed = (flags & 2u) != 0u;
		failed = (flags & 4u) != 0u;
		carryingTarget = (flags & 8u) != 0u;
		return true;
	}
};

inline std::string FormatCoopActivitySummary(const CoopActivityState &s)
{
	if(!s.active || s.kind == CoopActivityKind::None)
		return {};
	char buf[112]{};
	const unsigned mm = s.remainingSec / 60u;
	const unsigned ss = s.remainingSec % 60u;
	switch(s.kind){
	case CoopActivityKind::Rampage:
		std::snprintf(buf, sizeof(buf), "RAMPAGE %u/%u KILLS | %u:%02u | $%u",
		              unsigned(s.progress), unsigned(s.target), mm, ss, unsigned(s.totalRewardCash));
		return buf;
	case CoopActivityKind::Vigilante:
		std::snprintf(buf, sizeof(buf), "VIGILANTE LVL %u | %u:%02u | $%u",
		              unsigned(s.level), mm, ss, unsigned(s.totalRewardCash));
		return buf;
	case CoopActivityKind::Paramedic:
		std::snprintf(buf, sizeof(buf), "PARAMEDIC LVL %u (%s) | %u:%02u | $%u",
		              unsigned(s.level), s.carryingTarget ? "TO HOSPITAL" : "PICKUP",
		              mm, ss, unsigned(s.totalRewardCash));
		return buf;
	case CoopActivityKind::Firefighter:
		std::snprintf(buf, sizeof(buf), "FIREFIGHTER LVL %u (SPRAY FIRE) | %u:%02u | $%u",
		              unsigned(s.level), mm, ss, unsigned(s.totalRewardCash));
		return buf;
	case CoopActivityKind::Taxi:
		std::snprintf(buf, sizeof(buf), "TAXI FARE #%u (%s) | %u:%02u | $%u",
		              unsigned(s.level), s.carryingTarget ? "DROP-OFF" : "PICKUP",
		              mm, ss, unsigned(s.totalRewardCash));
		return buf;
	default:
		return {};
	}
}

// Data-free server state machine for shared GTA III Co-op Side-Activities (zero main.scm rewrite!).
class CoopActivityController {
public:
	void Reset()
	{
		state_ = CoopActivityState{};
		deadlineMs_ = 0;
		lastBroadcastSec_ = 0xFFFFFFFFu;
		rngSeq_ = 1;
	}

	const CoopActivityState &State() const { return state_; }

	bool Start(CoopActivityKind kind, uint8_t starterPlayerId, const Vec3 &anchorPos, uint32_t nowMs)
	{
		if(kind == CoopActivityKind::None)
			return Stop();
		state_ = CoopActivityState{};
		state_.kind = kind;
		state_.active = true;
		state_.level = 1u;
		state_.starterPlayerId = starterPlayerId;
		state_.carryingTarget = false;
		state_.carrierPlayerId = kInvalidPlayerId;
		anchorIsland_ = ClassifyIsland(anchorPos);

		uint32_t durationSec = 90u;
		switch(kind){
		case CoopActivityKind::Rampage:
			state_.target = 20u;
			durationSec = 120u;
			state_.targetPos = anchorPos;
			break;
		case CoopActivityKind::Vigilante:
			state_.target = 1u;
			durationSec = 90u;
			state_.targetPos = PickStreetSpot(anchorIsland_, anchorPos, 120.0f);
			break;
		case CoopActivityKind::Paramedic:
			state_.target = 1u;
			durationSec = 90u;
			state_.targetPos = PickStreetSpot(anchorIsland_, anchorPos, 100.0f);
			state_.dropoffPos = HospitalForIsland(anchorIsland_);
			break;
		case CoopActivityKind::Firefighter:
			state_.target = 1u;
			durationSec = 90u;
			state_.targetPos = PickStreetSpot(anchorIsland_, anchorPos, 110.0f);
			break;
		case CoopActivityKind::Taxi:
			state_.target = 1u;
			durationSec = 75u;
			state_.targetPos = PickStreetSpot(anchorIsland_, anchorPos, 90.0f);
			state_.dropoffPos = PickStreetSpot(anchorIsland_, state_.targetPos, 160.0f);
			break;
		default:
			return false;
		}
		state_.remainingSec = static_cast<uint16_t>(durationSec);
		deadlineMs_ = nowMs + durationSec * 1000u;
		lastBroadcastSec_ = durationSec;
		return true;
	}

	bool Stop()
	{
		if(!state_.active && state_.kind == CoopActivityKind::None)
			return false;
		state_ = CoopActivityState{};
		deadlineMs_ = 0;
		lastBroadcastSec_ = 0xFFFFFFFFu;
		return true;
	}

	// Called on ambient enemy kill / car wreck (Rampage, Vigilante) or WaterCannon hit near fire (Firefighter).
	bool RecordProgressEvent(CoopActivityKind matchKind, const Vec3 &eventPos, uint32_t nowMs,
	                         uint32_t &outCashAwarded)
	{
		outCashAwarded = 0u;
		if(!state_.active || state_.kind != matchKind)
			return false;

		if(matchKind == CoopActivityKind::Rampage){
			state_.progress += 1u;
			outCashAwarded = 150u;
			state_.totalRewardCash += outCashAwarded;
			if(state_.progress >= state_.target){
				const uint32_t bonus = 5000u;
				outCashAwarded += bonus;
				state_.totalRewardCash += bonus;
				state_.active = false;
				state_.completed = true;
				state_.remainingSec = 0u;
			}
			return true;
		}
		if(matchKind == CoopActivityKind::Vigilante){
			if(Dist2DSq(eventPos, state_.targetPos) > 45.0f * 45.0f || std::fabs(eventPos.z - state_.targetPos.z) > 10.0f)
				return false;
			return AdvanceLevel(nowMs, 500u * state_.level, 45u, eventPos, outCashAwarded);
		}
		if(matchKind == CoopActivityKind::Firefighter){
			if(Dist2DSq(eventPos, state_.targetPos) > 22.0f * 22.0f || std::fabs(eventPos.z - state_.targetPos.z) > 8.0f)
				return false;
			return AdvanceLevel(nowMs, 400u * state_.level, 40u, eventPos, outCashAwarded);
		}
		return false;
	}

	bool Step(uint32_t nowMs, const std::vector<CoopActivityPlayerInput> &players,
	          uint32_t &outCashAwarded)
	{
		outCashAwarded = 0u;
		if(!state_.active)
			return false;
		bool changed = false;

		if(nowMs >= deadlineMs_){
			state_.active = false;
			state_.failed = true;
			state_.remainingSec = 0u;
			return true;
		}
		const uint16_t remSec = static_cast<uint16_t>((deadlineMs_ - nowMs + 999u) / 1000u);
		if(remSec != lastBroadcastSec_){
			state_.remainingSec = remSec;
			lastBroadcastSec_ = remSec;
			changed = true;
		}

		if(state_.kind == CoopActivityKind::Paramedic || state_.kind == CoopActivityKind::Taxi){
			if(!state_.carryingTarget){
				for(const auto &p : players){
					if(!p.alive || !p.inVehicle) continue;
					if(p.speedMps > 7.5f) continue; // Slow down to pick up patient / fare cleanly!
					if(Dist2DSq(p.position, state_.targetPos) <= 10.0f * 10.0f &&
					   std::fabs(p.position.z - state_.targetPos.z) <= 6.0f){
						state_.carryingTarget = true;
						state_.carrierPlayerId = p.playerId;
						deadlineMs_ += (state_.kind == CoopActivityKind::Paramedic ? 25000u : 20000u);
						state_.remainingSec = static_cast<uint16_t>((deadlineMs_ - nowMs + 999u) / 1000u);
						lastBroadcastSec_ = state_.remainingSec;
						return true;
					}
				}
			}else{
				// Check carrier reached hospital / fare destination (or dropped off if carrier died).
				bool carrierAlive = false;
				for(const auto &p : players){
					if(p.playerId != state_.carrierPlayerId) continue;
					if(p.alive){
						carrierAlive = true;
						if(p.speedMps <= 10.0f &&
						   Dist2DSq(p.position, state_.dropoffPos) <= 12.0f * 12.0f &&
						   std::fabs(p.position.z - state_.dropoffPos.z) <= 6.0f){
							const uint32_t reward = (state_.kind == CoopActivityKind::Paramedic)
								? (350u * state_.level)
								: (300u * state_.level);
							return AdvanceLevel(nowMs, reward, 35u, p.position, outCashAwarded);
						}
					}
				}
				if(!carrierAlive){
					state_.carryingTarget = false;
					state_.carrierPlayerId = kInvalidPlayerId;
					changed = true;
				}
			}
		}
		return changed;
	}

private:
	static float Dist2DSq(const Vec3 &a, const Vec3 &b)
	{
		const float dx = a.x - b.x;
		const float dy = a.y - b.y;
		return dx * dx + dy * dy;
	}

	static uint8_t ClassifyIsland(const Vec3 &pos)
	{
		if(pos.x >= 550.0f) return 0u;   // Portland
		if(pos.x >= -500.0f) return 1u;  // Staunton
		return 2u;                        // Shoreside
	}

	static Vec3 HospitalForIsland(uint8_t island)
	{
		if(island == 0u) return { 1144.0f, -596.0f, 14.9f };  // Sweeney General (Portland)
		if(island == 1u) return { 183.0f, -17.5f, 16.2f };    // Carson General (Staunton)
		return { -1255.0f, -135.5f, 58.8f };                   // Hope Medical (Shoreside)
	}

	Vec3 PickStreetSpot(uint8_t island, const Vec3 &avoidPos, float minDistM)
	{
		static constexpr Vec3 kPortlandSpots[8] = {
			{ 892.0f,  -426.0f, 15.0f },  // Red Light
			{ 995.0f,  -690.0f, 14.9f },  // Chinatown
			{ 1210.0f, -822.0f, 15.0f },  // Portland Harbor
			{ 1185.0f, -325.0f, 20.0f },  // Saint Mark's
			{ 1035.0f, -175.0f, 15.0f },  // Hepburn Heights
			{ 920.0f,  -95.0f,  14.9f },  // Harwood
			{ 1110.0f, -520.0f, 14.9f },  // Portland View
			{ 840.0f,  -615.0f, 14.9f }   // Callahan Point
		};
		static constexpr Vec3 kStauntonSpots[8] = {
			{ 38.75f,  -725.37f, 22.8f }, // Belleville Park
			{ 96.8f,   -1001.0f, 26.0f }, // Bedford Point North
			{ 340.5f,  -1123.5f, 25.9f }, // Torrington
			{ 87.25f,  -1548.5f, 28.3f }, // Bedford Point South
			{ 195.0f,  -545.0f,  26.0f }, // Newport
			{ 183.5f,  -120.0f,  16.2f }, // Rockford
			{ 245.0f,  -1355.0f, 26.0f }, // Torrington Docks
			{ 210.0f,  -845.0f,  26.0f }  // Liberty Campus
		};
		static constexpr Vec3 kShoresideSpots[6] = {
			{ -1075.0f, -60.0f,  59.0f }, // Pike Creek
			{ -1255.0f, -610.0f, 11.2f }, // Francis Airport
			{ -720.0f,  180.0f,  59.0f }, // Cochrane Dam
			{ -685.6f,  -110.0f, 45.0f }, // Cedar Grove
			{ -1042.0f, -195.0f, 39.0f }, // Wichita Gardens
			{ -1210.0f, -565.0f, 11.2f }  // Airport Terminal
		};
		const Vec3 *arr = (island == 0u) ? kPortlandSpots : ((island == 1u) ? kStauntonSpots : kShoresideSpots);
		const size_t count = (island == 2u) ? 6u : 8u;
		const float minSq = minDistM * minDistM;
		for(size_t tries = 0; tries < count; ++tries){
			const size_t idx = (rngSeq_++ * 3u + tries) % count;
			if(Dist2DSq(arr[idx], avoidPos) >= minSq)
				return arr[idx];
		}
		return arr[(rngSeq_++) % count];
	}

	bool AdvanceLevel(uint32_t nowMs, uint32_t reward, uint32_t bonusSec,
	                  const Vec3 &fromPos, uint32_t &outCashAwarded)
	{
		outCashAwarded = reward;
		state_.totalRewardCash += reward;
		state_.progress += 1u;
		state_.level = static_cast<uint8_t>(std::min<uint32_t>(99u, static_cast<uint32_t>(state_.level) + 1u));
		state_.carryingTarget = false;
		state_.carrierPlayerId = kInvalidPlayerId;
		anchorIsland_ = ClassifyIsland(fromPos);
		state_.targetPos = PickStreetSpot(anchorIsland_, fromPos, 110.0f);
		if(state_.kind == CoopActivityKind::Paramedic)
			state_.dropoffPos = HospitalForIsland(anchorIsland_);
		else if(state_.kind == CoopActivityKind::Taxi)
			state_.dropoffPos = PickStreetSpot(anchorIsland_, state_.targetPos, 150.0f);
		deadlineMs_ = std::max(deadlineMs_, nowMs) + bonusSec * 1000u;
		state_.remainingSec = static_cast<uint16_t>((deadlineMs_ - nowMs + 999u) / 1000u);
		lastBroadcastSec_ = state_.remainingSec;
		return true;
	}

	CoopActivityState state_{};
	uint8_t anchorIsland_ = 0u;
	uint32_t deadlineMs_ = 0u;
	uint32_t lastBroadcastSec_ = 0xFFFFFFFFu;
	uint32_t rngSeq_ = 1u;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_COOP_ACTIVITIES_H
