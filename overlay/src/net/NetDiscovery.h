#pragma once
#ifndef LIBERTYVR_NET_DISCOVERY_H
#define LIBERTYVR_NET_DISCOVERY_H

#include "NetProtocol.h"
#include "NetTransport.h"

#include <cstdint>
#include <string>
#include <vector>

namespace lcvr::net {

struct DiscoveredLanServer {
	std::string hostIp;
	LanDiscoveryBeacon beacon{};
	uint32_t lastSeenMs = 0;
};

// Non-blocking UDP LAN discovery responder (default UDP port 23315, or 0 for ephemeral test port).
// Listens for [kProtocolMagic][PacketType::DiscoveryQuery] packets and replies with LanDiscoveryBeacon.
class LanDiscoveryResponder {
public:
	LanDiscoveryResponder();
	~LanDiscoveryResponder();

	LanDiscoveryResponder(const LanDiscoveryResponder &) = delete;
	LanDiscoveryResponder &operator=(const LanDiscoveryResponder &) = delete;

	bool Start(uint16_t discoveryPort = kDefaultDiscoveryPort);
	void Stop();
	bool IsRunning() const { return socketValid_; }
	uint16_t BoundPort() const { return boundPort_; }

	// Polls incoming queries and immediately responds with currentBeacon. Returns query count handled.
	int PollAndRespond(const LanDiscoveryBeacon &currentBeacon);

private:
	intptr_t sock_ = -1;
	bool socketValid_ = false;
	uint16_t boundPort_ = 0;
};

// Non-blocking UDP LAN discovery scanner for the LovePad PDA "Net" App & desktop launcher.
class LanDiscoveryScanner {
public:
	static constexpr uint32_t kDefaultServerTtlMs = 6000;

	LanDiscoveryScanner();
	~LanDiscoveryScanner();

	LanDiscoveryScanner(const LanDiscoveryScanner &) = delete;
	LanDiscoveryScanner &operator=(const LanDiscoveryScanner &) = delete;

	bool Start();
	void Stop();
	bool IsRunning() const { return socketValid_; }

	// Sends a DiscoveryQuery datagram to targetHost (default LAN broadcast 255.255.255.255).
	bool SendQuery(uint16_t targetPort = kDefaultDiscoveryPort,
	               const std::string &targetHost = "255.255.255.255");

	// Receives incoming DiscoveryBeacon replies and prunes stale entries older than ttlMs.
	void Poll(uint32_t nowMs, uint32_t ttlMs = kDefaultServerTtlMs);

	const std::vector<DiscoveredLanServer> &Servers() const { return servers_; }
	void Clear() { servers_.clear(); }

private:
	intptr_t sock_ = -1;
	bool socketValid_ = false;
	std::vector<DiscoveredLanServer> servers_;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_DISCOVERY_H
