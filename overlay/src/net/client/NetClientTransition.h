#pragma once
#ifndef LIBERTYVR_NET_CLIENT_TRANSITION_H
#define LIBERTYVR_NET_CLIENT_TRANSITION_H

#include "NetProtocol.h"

#include <cstdint>
#include <string>

namespace lcvr {
namespace net {

// Hard world-reload session transitions between Singleplayer (main.scm active) and
// Multiplayer (missionless server-authoritative world). Always executed at the top
// of the main frame loop (outside CGame::Process / CWorld::Process) so CGame::ShutDownForRestart
// and CGame::InitialiseWhenRestarting leave zero cross-session entity or script residue.
enum class SessionTransitionKind : uint8_t {
	None = 0,
	HostListenServer = 1,
	JoinDirect = 2,
	JoinRoomCode = 3,
	ReturnToSinglePlayer = 4,
	RestoreQuickSnapshot = 5,
	ReturnToMainMenu = 6,
	ReloadStoryCoopHostWorld = 7
};

struct SessionTransitionRequest {
	SessionTransitionKind kind = SessionTransitionKind::None;
	GameModeId mode = GameModeId::FreeRoamCoop;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	std::string hostIp = "127.0.0.1";
	uint16_t port = kDefaultGamePort;
	std::string roomCode;
	// Story Co-op campaign start save path (empty = New Co-op Campaign)
	std::string coopSavePath;
	uint64_t coopCampaignId = 0;
	bool coopReloadFromSpSlot = false;
	bool fromMainMenu = false;

	bool Pending() const { return kind != SessionTransitionKind::None; }
	void Clear() { *this = SessionTransitionRequest{}; }

	bool EntersMultiplayer() const
	{
		return kind == SessionTransitionKind::HostListenServer ||
		       kind == SessionTransitionKind::JoinDirect ||
		       kind == SessionTransitionKind::JoinRoomCode;
	}
};

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_CLIENT_TRANSITION_H
