#pragma once
#ifndef LIBERTYVR_NET_TRANSPORT_H
#define LIBERTYVR_NET_TRANSPORT_H

#include "NetManifest.h"
#include "NetProtocol.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

using PeerHandle = uint32_t;
constexpr PeerHandle kInvalidPeerHandle = 0;

struct TransportEvent {
	enum class Type : uint8_t {
		Connected = 0,
		Disconnected = 1,
		Packet = 2
	};
	Type type = Type::Packet;
	PeerHandle peer = kInvalidPeerHandle;
	Channel channel = Channel::Control;
	std::vector<uint8_t> payload;
};

struct TransportStats {
	uint64_t bytesSent = 0;
	uint64_t bytesReceived = 0;
	uint64_t packetsSent = 0;
	uint64_t packetsReceived = 0;
	uint64_t packetsDroppedSim = 0;
};

struct RawDatagram {
	std::string fromIp;
	uint16_t fromPort = 0;
	std::vector<uint8_t> data;
};

class INetTransport {
public:
	virtual ~INetTransport() = default;

	virtual bool BindServer(uint16_t port, uint8_t maxPeers) = 0;
	virtual bool ConnectClient(const std::string &host, uint16_t port) = 0;
	virtual void Disconnect(PeerHandle peer) = 0;
	virtual void Shutdown() = 0;

	virtual bool Send(PeerHandle peer, Channel channel, const uint8_t *data, size_t size) = 0;
	virtual void Flush() {}
	virtual void Poll(uint32_t nowMs, std::vector<TransportEvent> &outEvents) = 0;

	virtual uint16_t LocalBoundPort() const = 0;
	virtual TransportStats GetStats() const = 0;

	// Optional NAT hole-punch, raw single-socket broker mux & peer IP inspection
	// (supported by EnetUdpTransport; no-op in loopback).
	virtual bool BindClientEphemeral() { return false; }
	virtual bool SendRawPunchDatagram(const std::string &/*ip*/, uint16_t /*port*/) { return false; }
	virtual bool SendRawDatagram(const std::string &/*host*/, uint16_t /*port*/,
	                             const uint8_t * /*data*/, size_t /*len*/) { return false; }
	virtual bool PopInterceptedRawDatagram(RawDatagram &/*out*/) { return false; }
	virtual std::string GetPeerRemoteIp(PeerHandle /*peer*/) const { return {}; }
};

// LAN discovery beacon payload (broadcast/responded over UDP port 23315).
struct LanDiscoveryBeacon {
	uint32_t magic = kProtocolMagic;
	uint16_t protocolVersion = kProtocolVersion;
	uint16_t gamePort = kDefaultGamePort;
	uint8_t activePlayers = 0;
	uint8_t maxPlayers = 16;
	HostTier hostTier = HostTier::DedicatedServer;
	GameModeId mode = GameModeId::FreeRoamNoTraffic;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	std::string roomCode;
	std::string serverName;
	EngineVariant engine = EngineVariant::Classic;
	WeaponTableVariant weapons = WeaponTableVariant::StockGta3;

	void Encode(ByteWriter &w) const
	{
		w.WriteU32(magic);
		w.WriteU8(static_cast<uint8_t>(PacketType::DiscoveryBeacon));
		w.WriteU16(protocolVersion);
		w.WriteU16(gamePort);
		w.WriteU8(activePlayers);
		w.WriteU8(maxPlayers);
		w.WriteU8(static_cast<uint8_t>(hostTier));
		w.WriteU8(static_cast<uint8_t>(mode));
		w.WriteU8(static_cast<uint8_t>(arena));
		w.WriteString(roomCode, 16);
		w.WriteString(serverName, 48);
		w.WriteU8(static_cast<uint8_t>(engine));
		w.WriteU8(static_cast<uint8_t>(weapons));
	}

	bool Decode(ByteReader &r)
	{
		uint8_t ptype = 0, tier = 0, gm = 0, ar = 0;
		if(!r.ReadU32(magic) || magic != kProtocolMagic ||
		   !r.ReadU8(ptype) || ptype != static_cast<uint8_t>(PacketType::DiscoveryBeacon) ||
		   !r.ReadU16(protocolVersion) || !r.ReadU16(gamePort) ||
		   !r.ReadU8(activePlayers) || !r.ReadU8(maxPlayers) ||
		   !r.ReadU8(tier) || !r.ReadU8(gm) || !r.ReadU8(ar) ||
		   !r.ReadString(roomCode, 16) || !r.ReadString(serverName, 48))
			return false;
		uint8_t eng = 0, wep = 0;
		if(r.Remaining() >= 2u){
			if(!r.ReadU8(eng) || !r.ReadU8(wep))
				return false;
		}
		if(tier > static_cast<uint8_t>(HostTier::DedicatedServer) ||
		   gm > static_cast<uint8_t>(GameModeId::StoryCoop) ||
		   ar > static_cast<uint8_t>(kMaxArenaMapId) ||
		   eng > static_cast<uint8_t>(EngineVariant::Upstate) ||
		   wep > static_cast<uint8_t>(WeaponTableVariant::TriPack3))
			return false;
		hostTier = static_cast<HostTier>(tier);
		mode = static_cast<GameModeId>(gm);
		arena = static_cast<ArenaMapId>(ar);
		engine = static_cast<EngineVariant>(eng);
		weapons = static_cast<WeaponTableVariant>(wep);
		return true;
	}
};

// Deterministic in-memory virtual network switch for reproducible unit & latency/loss testing.
struct LoopbackSimConfig {
	uint32_t baseLatencyMs = 0;
	uint32_t jitterMs = 0;
	uint8_t unreliableLossPercent = 0; // Applied only to unreliable channels (Snapshots/AmbientVoice)
	uint32_t rngSeed = 0x5EED1234u;
};

class LoopbackSimTransport;

class LoopbackNetworkHub {
public:
	explicit LoopbackNetworkHub(LoopbackSimConfig cfg = {}) : cfg_(cfg), rngState_(cfg.rngSeed ? cfg.rngSeed : 1u) {}

	struct QueuedFrame {
		uint32_t deliverAtMs = 0;
		TransportEvent ev{};
	};

	void RegisterServer(uint16_t port, LoopbackSimTransport *server)
	{
		servers_[port] = server;
	}

	void UnregisterServer(uint16_t port)
	{
		servers_.erase(port);
	}

	LoopbackSimTransport *FindServer(uint16_t port) const
	{
		auto it = servers_.find(port);
		return it != servers_.end() ? it->second : nullptr;
	}

	uint32_t NextDelayMs()
	{
		if(cfg_.jitterMs == 0)
			return cfg_.baseLatencyMs;
		const uint32_t r = NextRand();
		return cfg_.baseLatencyMs + (r % (cfg_.jitterMs + 1u));
	}

	bool ShouldDropUnreliable(Channel ch)
	{
		if(ch == Channel::Control || ch == Channel::Events)
			return false; // Reliable channels retransmit in ENet; model as lossless with latency
		if(cfg_.unreliableLossPercent == 0)
			return false;
		return (NextRand() % 100u) < cfg_.unreliableLossPercent;
	}

private:
	uint32_t NextRand()
	{
		uint32_t x = rngState_;
		x ^= x << 13u;
		x ^= x >> 17u;
		x ^= x << 5u;
		rngState_ = x;
		return x;
	}

	LoopbackSimConfig cfg_;
	uint32_t rngState_ = 1u;
	std::unordered_map<uint16_t, LoopbackSimTransport *> servers_;
};

class LoopbackSimTransport final : public INetTransport {
public:
	explicit LoopbackSimTransport(std::shared_ptr<LoopbackNetworkHub> hub) : hub_(std::move(hub)) {}
	~LoopbackSimTransport() override { Shutdown(); }

	bool BindServer(uint16_t port, uint8_t maxPeers) override
	{
		isServer_ = true;
		maxPeers_ = maxPeers;
		boundPort_ = (port == 0) ? kDefaultGamePort : port;
		hub_->RegisterServer(boundPort_, this);
		return true;
	}

	bool ConnectClient(const std::string & /*host*/, uint16_t port) override
	{
		LoopbackSimTransport *srv = hub_->FindServer(port);
		if(srv == nullptr || srv->peers_.size() >= srv->maxPeers_)
			return false;
		isServer_ = false;
		const PeerHandle srvPeerHandle = srv->nextPeerHandle_++;
		const PeerHandle cliPeerHandle = 1;
		srv->peers_[srvPeerHandle] = { this, cliPeerHandle };
		peers_[cliPeerHandle] = { srv, srvPeerHandle };

		const uint32_t delay = hub_->NextDelayMs();
		srv->Enqueue(nowMs_ + delay, { TransportEvent::Type::Connected, srvPeerHandle, Channel::Control, {} });
		Enqueue(nowMs_ + delay, { TransportEvent::Type::Connected, cliPeerHandle, Channel::Control, {} });
		return true;
	}

	void Disconnect(PeerHandle peer) override
	{
		auto it = peers_.find(peer);
		if(it == peers_.end())
			return;
		LoopbackSimTransport *remote = it->second.remote;
		const PeerHandle remoteHandle = it->second.remoteHandle;
		peers_.erase(it);
		if(remote != nullptr){
			remote->peers_.erase(remoteHandle);
			remote->Enqueue(nowMs_ + hub_->NextDelayMs(),
				{ TransportEvent::Type::Disconnected, remoteHandle, Channel::Control, {} });
		}
	}

	void Shutdown() override
	{
		std::vector<PeerHandle> handles;
		for(const auto &kv : peers_) handles.push_back(kv.first);
		for(PeerHandle h : handles) Disconnect(h);
		if(isServer_ && boundPort_ != 0 && hub_){
			hub_->UnregisterServer(boundPort_);
			boundPort_ = 0;
		}
	}

	bool Send(PeerHandle peer, Channel channel, const uint8_t *data, size_t size) override
	{
		auto it = peers_.find(peer);
		if(it == peers_.end() || it->second.remote == nullptr)
			return false;
		// Account for ENet/UDP framing overhead (28 B UDP/IP + 12 B ENet command header).
		stats_.bytesSent += size + 40u;
		stats_.packetsSent += 1u;

		if(hub_->ShouldDropUnreliable(channel)){
			stats_.packetsDroppedSim += 1u;
			return true;
		}
		TransportEvent ev{};
		ev.type = TransportEvent::Type::Packet;
		ev.peer = it->second.remoteHandle;
		ev.channel = channel;
		if(size > 0 && data != nullptr)
			ev.payload.assign(data, data + size);
		it->second.remote->Enqueue(nowMs_ + hub_->NextDelayMs(), std::move(ev));
		return true;
	}

	void Poll(uint32_t nowMs, std::vector<TransportEvent> &outEvents) override
	{
		nowMs_ = nowMs;
		outEvents.clear();
		std::deque<LoopbackNetworkHub::QueuedFrame> remaining;
		while(!inbox_.empty()){
			auto frame = std::move(inbox_.front());
			inbox_.pop_front();
			if(frame.deliverAtMs <= nowMs_){
				if(frame.ev.type == TransportEvent::Type::Packet){
					stats_.bytesReceived += frame.ev.payload.size() + 40u;
					stats_.packetsReceived += 1u;
				}
				outEvents.push_back(std::move(frame.ev));
			}else{
				remaining.push_back(std::move(frame));
			}
		}
		inbox_ = std::move(remaining);
	}

	uint16_t LocalBoundPort() const override { return boundPort_; }
	TransportStats GetStats() const override { return stats_; }

private:
	struct PeerLink {
		LoopbackSimTransport *remote = nullptr;
		PeerHandle remoteHandle = kInvalidPeerHandle;
	};

	void Enqueue(uint32_t deliverAtMs, TransportEvent ev)
	{
		inbox_.push_back({ deliverAtMs, std::move(ev) });
	}

	std::shared_ptr<LoopbackNetworkHub> hub_;
	bool isServer_ = false;
	uint8_t maxPeers_ = 32;
	uint16_t boundPort_ = 0;
	uint32_t nowMs_ = 0;
	PeerHandle nextPeerHandle_ = 1;
	std::unordered_map<PeerHandle, PeerLink> peers_;
	std::deque<LoopbackNetworkHub::QueuedFrame> inbox_;
	TransportStats stats_{};
};

// Real multi-channel ENet UDP transport (implemented in NetTransportEnet.cpp).
std::unique_ptr<INetTransport> CreateEnetUdpTransport();

} // namespace lcvr::net

#endif // LIBERTYVR_NET_TRANSPORT_H
