#include "NetTransport.h"

#include "enet/enet.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace lcvr::net {

namespace {

std::mutex gEnetInitMutex;
int gEnetRefCount = 0;

bool AcquireEnet()
{
	std::lock_guard<std::mutex> lock(gEnetInitMutex);
	if(gEnetRefCount == 0){
		if(enet_initialize() != 0)
			return false;
	}
	++gEnetRefCount;
	return true;
}

void ReleaseEnet()
{
	std::lock_guard<std::mutex> lock(gEnetInitMutex);
	if(gEnetRefCount > 0){
		--gEnetRefCount;
		if(gEnetRefCount == 0)
			enet_deinitialize();
	}
}

enet_uint32 FlagsForChannel(Channel ch)
{
	switch(ch){
	case Channel::Control:
	case Channel::Events:
		return ENET_PACKET_FLAG_RELIABLE;
	case Channel::Snapshots:
	case Channel::AmbientVoice:
		// ENet unreliable packets are sequenced by default (dropping older out-of-order packets).
		return 0;
	default:
		return ENET_PACKET_FLAG_RELIABLE;
	}
}

class EnetUdpTransport final : public INetTransport {
public:
	EnetUdpTransport()
	{
		initialized_ = AcquireEnet();
	}

	~EnetUdpTransport() override
	{
		Shutdown();
		if(initialized_){
			ReleaseEnet();
			initialized_ = false;
		}
	}

	bool BindServer(uint16_t port, uint8_t maxPeers) override
	{
		if(!initialized_)
			return false;
		Shutdown();

		ENetAddress addr{};
		addr.host = ENET_HOST_ANY;
		addr.port = port;

		host_ = enet_host_create(&addr, maxPeers, static_cast<size_t>(Channel::Count), 0, 0);
		if(host_ == nullptr)
			return false;
		host_->mtu = kMaxSafeMtu;
		boundPort_ = host_->address.port;
		isServer_ = true;
		return true;
	}

	bool ConnectClient(const std::string &hostStr, uint16_t port) override
	{
		if(!initialized_)
			return false;
		Shutdown();

		host_ = enet_host_create(nullptr, 1, static_cast<size_t>(Channel::Count), 0, 0);
		if(host_ == nullptr)
			return false;
		host_->mtu = kMaxSafeMtu;

		ENetAddress addr{};
		if(enet_address_set_host(&addr, hostStr.c_str()) != 0){
			Shutdown();
			return false;
		}
		addr.port = port;

		ENetPeer *peer = enet_host_connect(host_, &addr, static_cast<size_t>(Channel::Count), 0);
		if(peer == nullptr){
			Shutdown();
			return false;
		}
		isServer_ = false;
		const PeerHandle handle = nextPeerHandle_++;
		peer->data = reinterpret_cast<void *>(static_cast<uintptr_t>(handle));
		peers_[handle] = peer;
		return true;
	}

	void Disconnect(PeerHandle peerHandle) override
	{
		auto it = peers_.find(peerHandle);
		if(it == peers_.end())
			return;
		if(it->second != nullptr)
			enet_peer_disconnect(it->second, 0);
		peers_.erase(it);
	}

	void Shutdown() override
	{
		if(host_ != nullptr){
			for(auto &kv : peers_){
				if(kv.second != nullptr)
					enet_peer_reset(kv.second);
			}
			peers_.clear();
			enet_host_destroy(host_);
			host_ = nullptr;
		}
		boundPort_ = 0;
		isServer_ = false;
	}

	bool Send(PeerHandle peerHandle, Channel channel, const uint8_t *data, size_t size) override
	{
		if(host_ == nullptr)
			return false;
		auto it = peers_.find(peerHandle);
		if(it == peers_.end() || it->second == nullptr)
			return false;

		ENetPacket *pkt = enet_packet_create(data, size, FlagsForChannel(channel));
		if(pkt == nullptr)
			return false;

		if(enet_peer_send(it->second, static_cast<enet_uint8>(channel), pkt) != 0){
			enet_packet_destroy(pkt);
			return false;
		}
		enet_host_flush(host_);
		stats_.bytesSent += size + 40u;
		stats_.packetsSent += 1u;
		return true;
	}

	void Poll(uint32_t /*nowMs*/, std::vector<TransportEvent> &outEvents) override
	{
		outEvents.clear();
		if(host_ == nullptr)
			return;

		ENetEvent ev{};
		while(enet_host_service(host_, &ev, 0) > 0){
			switch(ev.type){
			case ENET_EVENT_TYPE_CONNECT: {
				PeerHandle handle = static_cast<PeerHandle>(reinterpret_cast<uintptr_t>(ev.peer->data));
				if(handle == kInvalidPeerHandle){
					handle = nextPeerHandle_++;
					ev.peer->data = reinterpret_cast<void *>(static_cast<uintptr_t>(handle));
				}
				// Detect crashed clients promptly (~5-8 s) so orphaned peds/vehicles hand over quickly
				// instead of stalling for ENet's 30 s default while still tolerating brief load spikes.
				enet_peer_timeout(ev.peer, 12, 4500, 8000);
				peers_[handle] = ev.peer;
				outEvents.push_back({ TransportEvent::Type::Connected, handle, Channel::Control, {} });
				break;
			}
			case ENET_EVENT_TYPE_DISCONNECT: {
				const PeerHandle handle = static_cast<PeerHandle>(reinterpret_cast<uintptr_t>(ev.peer->data));
				ev.peer->data = nullptr;
				peers_.erase(handle);
				if(handle != kInvalidPeerHandle)
					outEvents.push_back({ TransportEvent::Type::Disconnected, handle, Channel::Control, {} });
				break;
			}
			case ENET_EVENT_TYPE_RECEIVE: {
				const PeerHandle handle = static_cast<PeerHandle>(reinterpret_cast<uintptr_t>(ev.peer->data));
				if(handle != kInvalidPeerHandle && ev.packet != nullptr){
					TransportEvent te{};
					te.type = TransportEvent::Type::Packet;
					te.peer = handle;
					te.channel = ev.channelID < static_cast<enet_uint8>(Channel::Count)
						? static_cast<Channel>(ev.channelID)
						: Channel::Control;
					if(ev.packet->dataLength > 0 && ev.packet->data != nullptr)
						te.payload.assign(ev.packet->data, ev.packet->data + ev.packet->dataLength);
					stats_.bytesReceived += ev.packet->dataLength + 40u;
					stats_.packetsReceived += 1u;
					outEvents.push_back(std::move(te));
				}
				if(ev.packet != nullptr)
					enet_packet_destroy(ev.packet);
				break;
			}
			case ENET_EVENT_TYPE_NONE:
			default:
				break;
			}
		}
	}

	uint16_t LocalBoundPort() const override { return boundPort_; }
	TransportStats GetStats() const override { return stats_; }

	bool SendRawPunchDatagram(const std::string &ip, uint16_t port) override
	{
		if(host_ == nullptr || ip.empty() || port == 0u)
			return false;
		ENetAddress dst{};
		if(enet_address_set_host(&dst, ip.c_str()) != 0)
			return false;
		dst.port = port;
		static const uint8_t kPunchMagic[4] = { 'L', 'C', 'V', 'P' };
		ENetBuffer buf{};
		buf.data = const_cast<uint8_t *>(kPunchMagic);
		buf.dataLength = sizeof(kPunchMagic);
		return enet_socket_send(host_->socket, &dst, &buf, 1) >= 0;
	}

	std::string GetPeerRemoteIp(PeerHandle peerHandle) const override
	{
		auto it = peers_.find(peerHandle);
		if(it == peers_.end() || it->second == nullptr)
			return {};
		char ipBuf[64]{};
		if(enet_address_get_host_ip(&it->second->address, ipBuf, sizeof(ipBuf)) != 0)
			return {};
		return std::string(ipBuf);
	}

private:
	bool initialized_ = false;
	bool isServer_ = false;
	ENetHost *host_ = nullptr;
	uint16_t boundPort_ = 0;
	PeerHandle nextPeerHandle_ = 1;
	std::unordered_map<PeerHandle, ENetPeer *> peers_;
	TransportStats stats_{};
};

} // namespace

std::unique_ptr<INetTransport> CreateEnetUdpTransport()
{
	return std::make_unique<EnetUdpTransport>();
}

} // namespace lcvr::net
