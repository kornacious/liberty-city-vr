#pragma once
#ifndef LIBERTYVR_NET_ROOM_BROKER_H
#define LIBERTYVR_NET_ROOM_BROKER_H

#include "NetDiscovery.h"
#include "NetProtocol.h"
#include "NetTransport.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

std::string NormalizeRoomCode(const std::string &raw);

struct StunReflexiveEndpoint {
	bool valid = false;
	uint64_t txnId = 0;
	std::string publicIp;
	uint16_t publicPort = 0;
};

struct RoomLookupInfo {
	bool received = false;
	bool found = false;
	std::string roomCode;
	std::string hostPublicIp;
	uint16_t hostPublicPort = 0;
	uint16_t hostLocalGamePort = 0;
	uint16_t relayPort = 0;
	HostTier hostTier = HostTier::StandaloneHeadset;
	GameModeId mode = GameModeId::FreeRoamNoTraffic;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	uint8_t activePlayers = 0;
	uint8_t maxPlayers = 4;
	std::string serverName;
};

struct PublicRoomListing {
	std::string roomCode;
	std::string hostPublicIp;
	uint16_t hostPublicPort = 0;
	uint16_t hostLocalGamePort = 0;
	HostTier hostTier = HostTier::DesktopPcvr;
	EngineVariant engine = EngineVariant::Classic;
	WeaponTableVariant weapons = WeaponTableVariant::StockGta3;
	GameModeId mode = GameModeId::FreeRoamCoop;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	uint8_t activePlayers = 0;
	uint8_t maxPlayers = 4;
	bool hasPassword = false;
	std::string serverName;
};

struct RoomPunchHintInfo {
	std::string roomCode;
	std::string clientPublicIp;
	uint16_t clientPublicPort = 0;
};

struct RelayedDatagram {
	std::string roomCode;
	bool fromHost = false;
	uint64_t clientSlotToken = 0;
	std::vector<uint8_t> payload;
};

// Standalone data-free UDP broker for LC-XXXX room-code lookup, STUN reflexive address
// discovery, NAT hole-punch hints, and zero-trust encrypted fallback relay.
class NetRoomBroker {
public:
	static constexpr uint32_t kRoomTtlMs = 20000u;
	static constexpr uint32_t kRelayClientIdleMs = 30000u;
	static constexpr uint32_t kMaxRelayBytesPerSecPerRoom = 65536u; // 512 kbps cap
	static constexpr size_t kMaxRelayClientsPerRoom = 32u;

	NetRoomBroker();
	~NetRoomBroker();

	NetRoomBroker(const NetRoomBroker &) = delete;
	NetRoomBroker &operator=(const NetRoomBroker &) = delete;

	bool Start(uint16_t port = kDefaultBrokerPort);
	void Stop();
	int Poll(uint32_t nowMs);

	bool IsRunning() const { return socketValid_; }
	uint16_t BoundPort() const { return boundPort_; }
	size_t ActiveRoomCount() const { return rooms_.size(); }

private:
	struct EndpointKey {
		uint32_t ipv4NetOrder = 0;
		uint16_t portNetOrder = 0;

		bool operator==(const EndpointKey &o) const
		{
			return ipv4NetOrder == o.ipv4NetOrder && portNetOrder == o.portNetOrder;
		}
	};

	struct RelayClientEntry {
		EndpointKey endpoint{};
		uint32_t lastSeenMs = 0;
	};

	struct RoomEntry {
		std::string roomCode;
		std::array<uint8_t, 16> hostToken{};
		EndpointKey hostEndpoint{};
		std::string hostPublicIp;
		uint16_t hostPublicPort = 0;
		uint16_t hostLocalGamePort = 0;
		HostTier hostTier = HostTier::StandaloneHeadset;
		EngineVariant engine = EngineVariant::Classic;
		WeaponTableVariant weapons = WeaponTableVariant::StockGta3;
		GameModeId mode = GameModeId::FreeRoamNoTraffic;
		ArenaMapId arena = ArenaMapId::LibertyCity;
		uint8_t activePlayers = 0;
		uint8_t maxPlayers = 4;
		bool publicListed = false;
		bool hasPassword = false;
		std::string serverName;
		uint32_t lastRefreshMs = 0;
		uint32_t relayWindowStartMs = 0;
		uint32_t relayBytesThisSec = 0;
		std::unordered_map<uint64_t, RelayClientEntry> relayClients;
	};

	void HandlePacket(const uint8_t *buf, size_t len, uint32_t fromIpNet, uint16_t fromPortNet,
	                  const std::string &fromIpStr, uint16_t fromPortHost, uint32_t nowMs);
	void SendTo(uint32_t ipNet, uint16_t portNet, const uint8_t *data, size_t len);
	void PruneExpired(uint32_t nowMs);

	intptr_t sock_ = -1;
	bool socketValid_ = false;
	uint16_t boundPort_ = 0;
	std::unordered_map<std::string, RoomEntry> rooms_;
};

// Non-blocking UDP client used by listen-server hosts (to register & receive punch hints / relay)
// and joining clients (to resolve LC-XXXX room codes, probe STUN, or exchange relay frames).
class NetRoomBrokerClient {
public:
	NetRoomBrokerClient();
	~NetRoomBrokerClient();

	NetRoomBrokerClient(const NetRoomBrokerClient &) = delete;
	NetRoomBrokerClient &operator=(const NetRoomBrokerClient &) = delete;

	using RawSendFn = std::function<bool(const std::string &, uint16_t, const uint8_t *, size_t)>;

	bool Start(uint16_t localPort = 0);
	void Stop();
	bool IsRunning() const { return socketValid_ || static_cast<bool>(rawSender_); }
	uint16_t BoundPort() const { return boundPort_; }

	// Route broker sends over an external UDP socket (e.g. ENet host_->socket) for single-socket NAT punching.
	void SetRawSender(RawSendFn sender) { rawSender_ = std::move(sender); }
	void ClearRawSender() { rawSender_ = nullptr; }
	bool ProcessIncomingDatagram(const uint8_t *buf, size_t len);

	bool SendStunProbe(const std::string &brokerIp, uint16_t brokerPort, uint64_t txnId);
	bool SendRegister(const std::string &brokerIp, uint16_t brokerPort,
	                  const LanDiscoveryBeacon &beacon,
	                  const std::array<uint8_t, 16> &hostToken,
	                  bool publicListed = false,
	                  bool hasPassword = false);
	bool SendLookup(const std::string &brokerIp, uint16_t brokerPort,
	                const std::string &roomCode, uint16_t clientLocalPort = 0);
	bool SendPublicRoomListRequest(const std::string &brokerIp, uint16_t brokerPort);
	bool SendRelayToHost(const std::string &brokerIp, uint16_t brokerPort,
	                     const std::string &roomCode, uint64_t clientSlotToken,
	                     const uint8_t *data, size_t len);
	bool SendRelayToClient(const std::string &brokerIp, uint16_t brokerPort,
	                       const std::string &roomCode, uint64_t clientSlotToken,
	                       const uint8_t *data, size_t len);

	int Poll(uint32_t nowMs);

	const StunReflexiveEndpoint &LastStunEndpoint() const { return lastStun_; }
	bool LastRegisterAccepted() const { return lastRegisterAccepted_; }
	const RoomLookupInfo &LastLookupResult() const { return lastLookup_; }
	void ClearLookupResult() { lastLookup_ = RoomLookupInfo{}; }
	bool HasPublicRoomList() const { return hasPublicRoomList_; }
	const std::vector<PublicRoomListing> &PublicRooms() const { return publicRooms_; }
	void ClearPublicRoomList() { hasPublicRoomList_ = false; publicRooms_.clear(); }
	bool PopPunchHint(RoomPunchHintInfo &out);
	bool PopRelayedFrame(RelayedDatagram &out);

private:
	bool SendPacket(const std::string &ip, uint16_t port, const std::vector<uint8_t> &buf);

	intptr_t sock_ = -1;
	bool socketValid_ = false;
	uint16_t boundPort_ = 0;
	RawSendFn rawSender_{};
	StunReflexiveEndpoint lastStun_{};
	bool lastRegisterAccepted_ = false;
	RoomLookupInfo lastLookup_{};
	bool hasPublicRoomList_ = false;
	std::vector<PublicRoomListing> publicRooms_;
	std::deque<RoomPunchHintInfo> punchHints_;
	std::deque<RelayedDatagram> relayedFrames_;
};

// Zero-trust encrypted UDP relay INetTransport fallback via NetRoomBroker (for strict symmetric NATs).
// Wraps NetCoordinator/NetClientSession packets inside PacketType::RoomRelayFrame so the broker
// never sees plaintext beyond the initial X25519 public key exchange.
std::unique_ptr<INetTransport> CreateBrokerRelayTransport(
	const std::string &brokerIp,
	uint16_t brokerPort,
	const std::string &roomCode,
	uint64_t clientSlotToken = 0u,
	const LanDiscoveryBeacon *hostBeacon = nullptr,
	const std::array<uint8_t, 16> *hostToken = nullptr);

// Hybrid host transport combining direct ENet UDP peers (LAN + NAT-punched WAN) AND reliable
// broker-relayed peers (strict symmetric NAT / CGNAT) over the exact same ENet UDP socket.
std::unique_ptr<INetTransport> CreateHybridEnetRelayTransport(
	std::unique_ptr<INetTransport> enetPrimary,
	const std::string &brokerIp,
	uint16_t brokerPort,
	const std::string &roomCode,
	const LanDiscoveryBeacon &hostBeacon,
	const std::array<uint8_t, 16> &hostToken);

} // namespace lcvr::net

#endif // LIBERTYVR_NET_ROOM_BROKER_H
