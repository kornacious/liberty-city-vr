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

// Returns the primary non-loopback local IPv4 address (e.g. "192.168.1.42") via UDP route probe
// + interface enumeration, or empty string if offline.
std::string GetPrimaryLocalLanIpv4();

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

	// Proactively broadcasts currentBeacon to subnet-directed broadcasts + 255.255.255.255
	// on beaconPort (default 23316) so Android/Quest/Pico headsets discover each other even
	// when a router or Wi-Fi chipset filters one-way broadcast queries.
	bool BroadcastBeacon(const LanDiscoveryBeacon &currentBeacon,
	                     uint16_t beaconPort = static_cast<uint16_t>(kDefaultDiscoveryPort + 1));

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

	// Sends DiscoveryQuery to 255.255.255.255, 127.0.0.1, and every active local IPv4
	// subnet broadcast address (e.g. 192.168.1.255) for reliable Wi-Fi LAN discovery.
	// When restartUnicastSweep is true (or no sweep is currently running), queues an
	// ARP-safe two-pass paced /24 unicast sweep.
	bool SendBroadcastQueries(uint16_t targetPort = kDefaultDiscoveryPort,
	                          bool restartUnicastSweep = true);

	// Receives incoming DiscoveryBeacon replies and prunes stale entries older than ttlMs.
	void Poll(uint32_t nowMs, uint32_t ttlMs = kDefaultServerTtlMs);

	bool IsSweepActive() const {
		return sweepCursor_ < sweepTargetsHostOrder_.size() || sweepPassesRemaining_ > 0;
	}
	const std::vector<DiscoveredLanServer> &Servers() const { return servers_; }
	void Clear() { servers_.clear(); }

private:
	void PollSocket(intptr_t s, uint32_t nowMs);
	void PumpUnicastSweep(uint32_t nowMs);
	intptr_t sock_ = -1;
	intptr_t beaconSock_ = -1;
	bool socketValid_ = false;
	bool beaconSocketValid_ = false;
	uint16_t sweepPort_ = kDefaultDiscoveryPort;
	std::vector<uint32_t> sweepTargetsHostOrder_;
	size_t sweepCursor_ = 0;
	int sweepPassesRemaining_ = 0;
	uint32_t lastSweepBatchMs_ = 0;
	uint32_t nextSweepPassAtMs_ = 0;
	std::vector<DiscoveredLanServer> servers_;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_DISCOVERY_H
