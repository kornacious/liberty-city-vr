#include "NetRoomBroker.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lcvr::net {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kBadSocket = INVALID_SOCKET;

bool EnsureBrokerSocketsReady()
{
	static bool initialized = []() {
		WSADATA wsa{};
		return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
	}();
	return initialized;
}

void CloseBrokerSocket(intptr_t s)
{
	if(s != static_cast<intptr_t>(kBadSocket))
		closesocket(static_cast<NativeSocket>(s));
}

bool SetBrokerNonBlocking(NativeSocket s)
{
	u_long mode = 1;
	return ioctlsocket(s, FIONBIO, &mode) == 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket kBadSocket = -1;

bool EnsureBrokerSocketsReady() { return true; }

void CloseBrokerSocket(intptr_t s)
{
	if(s >= 0)
		::close(static_cast<int>(s));
}

bool SetBrokerNonBlocking(NativeSocket s)
{
	const int flags = fcntl(s, F_GETFL, 0);
	if(flags < 0) return false;
	return fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

} // namespace

std::string NormalizeRoomCode(const std::string &raw)
{
	std::string out;
	out.reserve(raw.size());
	for(char ch : raw){
		const unsigned char uc = static_cast<unsigned char>(ch);
		if(std::isalnum(uc) || ch == '-')
			out.push_back(static_cast<char>(std::toupper(uc)));
	}
	if(out.size() == 4 && out.find('-') == std::string::npos)
		out = "LC-" + out;
	if(out.size() > 16)
		out.resize(16);
	return out;
}

// ===========================================================================
// NetRoomBroker
// ===========================================================================

NetRoomBroker::NetRoomBroker() = default;
NetRoomBroker::~NetRoomBroker() { Stop(); }

bool NetRoomBroker::Start(uint16_t port)
{
	Stop();
	if(!EnsureBrokerSocketsReady())
		return false;

	NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, 0);
	if(s == kBadSocket)
		return false;

	int reuse = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	addr.sin_port = htons(port);

	if(::bind(s, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0){
		CloseBrokerSocket(static_cast<intptr_t>(s));
		return false;
	}
	if(!SetBrokerNonBlocking(s)){
		CloseBrokerSocket(static_cast<intptr_t>(s));
		return false;
	}

	sockaddr_in bound{};
	socklen_t boundLen = sizeof(bound);
	if(::getsockname(s, reinterpret_cast<sockaddr *>(&bound), &boundLen) == 0)
		boundPort_ = ntohs(bound.sin_port);
	else
		boundPort_ = port;

	sock_ = static_cast<intptr_t>(s);
	socketValid_ = true;
	return true;
}

void NetRoomBroker::Stop()
{
	if(socketValid_){
		CloseBrokerSocket(sock_);
		sock_ = -1;
		socketValid_ = false;
		boundPort_ = 0;
	}
	rooms_.clear();
}

void NetRoomBroker::SendTo(uint32_t ipNet, uint16_t portNet, const uint8_t *data, size_t len)
{
	if(!socketValid_ || data == nullptr || len == 0)
		return;
	sockaddr_in dst{};
	dst.sin_family = AF_INET;
	dst.sin_addr.s_addr = ipNet;
	dst.sin_port = portNet;
	::sendto(
		static_cast<NativeSocket>(sock_),
		reinterpret_cast<const char *>(data),
		static_cast<int>(len),
		0,
		reinterpret_cast<const sockaddr *>(&dst),
		sizeof(dst));
}

int NetRoomBroker::Poll(uint32_t nowMs)
{
	if(!socketValid_)
		return 0;

	int handled = 0;
	uint8_t buf[1500]{};
	for(int i = 0; i < 64; ++i){
		sockaddr_in from{};
		socklen_t fromLen = sizeof(from);
		const auto n = ::recvfrom(
			static_cast<NativeSocket>(sock_),
			reinterpret_cast<char *>(buf),
			static_cast<int>(sizeof(buf)),
			0,
			reinterpret_cast<sockaddr *>(&from),
			&fromLen);
		if(n <= 0)
			break;

		char ipBuf[INET_ADDRSTRLEN]{};
		if(::inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf)) == nullptr)
			continue;

		HandlePacket(buf, static_cast<size_t>(n),
		             from.sin_addr.s_addr, from.sin_port,
		             std::string(ipBuf), ntohs(from.sin_port), nowMs);
		++handled;
	}

	PruneExpired(nowMs);
	return handled;
}

void NetRoomBroker::PruneExpired(uint32_t nowMs)
{
	for(auto it = rooms_.begin(); it != rooms_.end(); ){
		if(nowMs >= it->second.lastRefreshMs && (nowMs - it->second.lastRefreshMs) > kRoomTtlMs){
			it = rooms_.erase(it);
			continue;
		}
		auto &clients = it->second.relayClients;
		for(auto cit = clients.begin(); cit != clients.end(); ){
			if(nowMs >= cit->second.lastSeenMs && (nowMs - cit->second.lastSeenMs) > kRelayClientIdleMs)
				cit = clients.erase(cit);
			else
				++cit;
		}
		++it;
	}
}

void NetRoomBroker::HandlePacket(const uint8_t *buf, size_t len, uint32_t fromIpNet, uint16_t fromPortNet,
                                 const std::string &fromIpStr, uint16_t fromPortHost, uint32_t nowMs)
{
	ByteReader r(buf, len);
	uint32_t magic = 0;
	uint8_t ptypeRaw = 0;
	if(!r.ReadU32(magic) || magic != kProtocolMagic || !r.ReadU8(ptypeRaw))
		return;

	switch(static_cast<PacketType>(ptypeRaw)){
	case PacketType::RoomStunBindingRequest: {
		uint64_t txnId = 0;
		if(!r.ReadU64(txnId)) return;
		ByteWriter reply(48);
		reply.WriteU32(kProtocolMagic);
		reply.WriteU8(static_cast<uint8_t>(PacketType::RoomStunBindingResponse));
		reply.WriteU64(txnId);
		reply.WriteString(fromIpStr, 40);
		reply.WriteU16(fromPortHost);
		SendTo(fromIpNet, fromPortNet, reply.Buffer().data(), reply.Size());
		break;
	}
	case PacketType::RoomRegisterRequest: {
		std::string rawCode, serverName;
		std::array<uint8_t, 16> hostToken{};
		uint16_t localGamePort = 0;
		uint8_t tierRaw = 0, modeRaw = 0, arenaRaw = 0, activePlayers = 0, maxPlayers = 0;
		if(!r.ReadString(rawCode, 16) || !r.ReadBytes(hostToken.data(), hostToken.size()) ||
		   !r.ReadU16(localGamePort) || !r.ReadU8(tierRaw) || !r.ReadU8(modeRaw) ||
		   !r.ReadU8(arenaRaw) || !r.ReadU8(activePlayers) || !r.ReadU8(maxPlayers) ||
		   !r.ReadString(serverName, 40))
			return;
		bool publicListed = false;
		bool hasPassword = false;
		EngineVariant engineVar = EngineVariant::Classic;
		WeaponTableVariant wepVar = WeaponTableVariant::StockGta3;
		if(r.Remaining() >= 3u){
			uint8_t regFlags = 0, engRaw = 0, wepRaw = 0;
			if(r.ReadU8(regFlags) && r.ReadU8(engRaw) && r.ReadU8(wepRaw)){
				publicListed = (regFlags & 1u) != 0u;
				hasPassword = (regFlags & 2u) != 0u;
				engineVar = (engRaw <= static_cast<uint8_t>(EngineVariant::Upstate))
					? static_cast<EngineVariant>(engRaw) : EngineVariant::Classic;
				wepVar = (wepRaw <= static_cast<uint8_t>(WeaponTableVariant::TriPack3))
					? static_cast<WeaponTableVariant>(wepRaw) : WeaponTableVariant::StockGta3;
			}
		}

		const std::string code = NormalizeRoomCode(rawCode);
		bool accepted = false;
		if(!code.empty()){
			auto it = rooms_.find(code);
			if(it == rooms_.end()){
				if(rooms_.size() < 256u){
					RoomEntry e{};
					e.roomCode = code;
					e.hostToken = hostToken;
					e.hostEndpoint = { fromIpNet, fromPortNet };
					e.hostPublicIp = fromIpStr;
					e.hostPublicPort = fromPortHost;
					e.hostLocalGamePort = localGamePort;
					e.hostTier = static_cast<HostTier>(tierRaw);
					e.engine = engineVar;
					e.weapons = wepVar;
					e.mode = static_cast<GameModeId>(modeRaw);
					e.arena = static_cast<ArenaMapId>(arenaRaw);
					e.activePlayers = activePlayers;
					e.maxPlayers = maxPlayers;
					e.publicListed = publicListed;
					e.hasPassword = hasPassword;
					e.serverName = serverName;
					e.lastRefreshMs = nowMs;
					e.relayWindowStartMs = nowMs;
					rooms_[code] = std::move(e);
					accepted = true;
				}
			}else if(it->second.hostToken == hostToken){
				RoomEntry &e = it->second;
				e.hostEndpoint = { fromIpNet, fromPortNet };
				e.hostPublicIp = fromIpStr;
				e.hostPublicPort = fromPortHost;
				e.hostLocalGamePort = localGamePort;
				e.hostTier = static_cast<HostTier>(tierRaw);
				e.engine = engineVar;
				e.weapons = wepVar;
				e.mode = static_cast<GameModeId>(modeRaw);
				e.arena = static_cast<ArenaMapId>(arenaRaw);
				e.activePlayers = activePlayers;
				e.maxPlayers = maxPlayers;
				e.publicListed = publicListed;
				e.hasPassword = hasPassword;
				e.serverName = serverName;
				e.lastRefreshMs = nowMs;
				accepted = true;
			}
		}

		ByteWriter ack(64);
		ack.WriteU32(kProtocolMagic);
		ack.WriteU8(static_cast<uint8_t>(PacketType::RoomRegisterAck));
		ack.WriteU8(accepted ? 1u : 0u);
		ack.WriteString(code, 16);
		ack.WriteString(fromIpStr, 40);
		ack.WriteU16(fromPortHost);
		SendTo(fromIpNet, fromPortNet, ack.Buffer().data(), ack.Size());
		break;
	}
	case PacketType::RoomLookupRequest: {
		std::string rawCode;
		uint16_t clientLocalPort = 0;
		if(!r.ReadString(rawCode, 16) || !r.ReadU16(clientLocalPort))
			return;
		(void)clientLocalPort;

		const std::string code = NormalizeRoomCode(rawCode);
		auto it = rooms_.find(code);
		const bool found = (it != rooms_.end());

		ByteWriter resp(128);
		resp.WriteU32(kProtocolMagic);
		resp.WriteU8(static_cast<uint8_t>(PacketType::RoomLookupResponse));
		resp.WriteU8(found ? 1u : 0u);
		resp.WriteString(code, 16);
		if(found){
			const RoomEntry &e = it->second;
			resp.WriteString(e.hostPublicIp, 40);
			resp.WriteU16(e.hostPublicPort);
			resp.WriteU16(e.hostLocalGamePort);
			resp.WriteU16(boundPort_);
			resp.WriteU8(static_cast<uint8_t>(e.hostTier));
			resp.WriteU8(static_cast<uint8_t>(e.mode));
			resp.WriteU8(static_cast<uint8_t>(e.arena));
			resp.WriteU8(e.activePlayers);
			resp.WriteU8(e.maxPlayers);
			resp.WriteString(e.serverName, 40);

			// Notify host of client's reflexive endpoint to assist NAT hole-punching.
			ByteWriter punch(64);
			punch.WriteU32(kProtocolMagic);
			punch.WriteU8(static_cast<uint8_t>(PacketType::RoomPunchHint));
			punch.WriteString(code, 16);
			punch.WriteString(fromIpStr, 40);
			punch.WriteU16(fromPortHost);
			SendTo(e.hostEndpoint.ipv4NetOrder, e.hostEndpoint.portNetOrder,
			       punch.Buffer().data(), punch.Size());
		}
		SendTo(fromIpNet, fromPortNet, resp.Buffer().data(), resp.Size());
		break;
	}
	case PacketType::RoomRelayFrame: {
		std::string rawCode;
		uint8_t toHost = 0;
		uint64_t clientSlotToken = 0;
		uint16_t payloadLen = 0;
		if(!r.ReadString(rawCode, 16) || !r.ReadU8(toHost) ||
		   !r.ReadU64(clientSlotToken) || !r.ReadU16(payloadLen))
			return;
		if(payloadLen == 0 || payloadLen > kMaxSafeMtu || r.Remaining() < payloadLen)
			return;

		const std::string code = NormalizeRoomCode(rawCode);
		auto it = rooms_.find(code);
		if(it == rooms_.end())
			return;
		RoomEntry &room = it->second;

		if(nowMs >= room.relayWindowStartMs + 1000u){
			room.relayWindowStartMs = nowMs;
			room.relayBytesThisSec = 0;
		}
		if(room.relayBytesThisSec + payloadLen > kMaxRelayBytesPerSecPerRoom)
			return;
		room.relayBytesThisSec += payloadLen;

		std::vector<uint8_t> payload(payloadLen);
		if(!r.ReadBytes(payload.data(), payloadLen))
			return;

		ByteWriter fwd(32 + payloadLen);
		fwd.WriteU32(kProtocolMagic);
		fwd.WriteU8(static_cast<uint8_t>(PacketType::RoomRelayFrame));
		fwd.WriteString(code, 16);

		if(toHost != 0){
			// Client -> Host zero-trust encrypted relay
			auto cit = room.relayClients.find(clientSlotToken);
			if(cit == room.relayClients.end() && room.relayClients.size() >= kMaxRelayClientsPerRoom)
				return;
			room.relayClients[clientSlotToken] = { { fromIpNet, fromPortNet }, nowMs };
			fwd.WriteU8(0u); // fromHost = false (client -> host)
			fwd.WriteU64(clientSlotToken);
			fwd.WriteU16(payloadLen);
			fwd.WriteBytes(payload.data(), payloadLen);
			SendTo(room.hostEndpoint.ipv4NetOrder, room.hostEndpoint.portNetOrder,
			       fwd.Buffer().data(), fwd.Size());
		}else{
			// Host -> Client relay (verify packet came from registered host endpoint)
			if(!(room.hostEndpoint == EndpointKey{ fromIpNet, fromPortNet }))
				return;
			auto cit = room.relayClients.find(clientSlotToken);
			if(cit == room.relayClients.end())
				return;
			cit->second.lastSeenMs = nowMs;
			fwd.WriteU8(1u); // fromHost = true (host -> client)
			fwd.WriteU64(clientSlotToken);
			fwd.WriteU16(payloadLen);
			fwd.WriteBytes(payload.data(), payloadLen);
			SendTo(cit->second.endpoint.ipv4NetOrder, cit->second.endpoint.portNetOrder,
			       fwd.Buffer().data(), fwd.Size());
		}
		break;
	}
	case PacketType::RoomListRequest: {
		std::vector<const RoomEntry *> pub;
		pub.reserve(rooms_.size());
		for(const auto &kv : rooms_){
			if(kv.second.publicListed)
				pub.push_back(&kv.second);
		}
		std::sort(pub.begin(), pub.end(), [](const RoomEntry *a, const RoomEntry *b) {
			if(a->activePlayers != b->activePlayers)
				return a->activePlayers > b->activePlayers;
			return a->lastRefreshMs > b->lastRefreshMs;
		});
		const size_t maxSend = std::min<size_t>(pub.size(), 12u);
		ByteWriter resp(64u + maxSend * 84u);
		resp.WriteU32(kProtocolMagic);
		resp.WriteU8(static_cast<uint8_t>(PacketType::RoomListResponse));
		resp.WriteU8(static_cast<uint8_t>(maxSend));
		for(size_t i = 0; i < maxSend; ++i){
			const RoomEntry &e = *pub[i];
			resp.WriteString(e.roomCode, 16);
			resp.WriteString(e.hostPublicIp, 40);
			resp.WriteU16(e.hostPublicPort);
			resp.WriteU16(e.hostLocalGamePort);
			resp.WriteU8(static_cast<uint8_t>(e.hostTier));
			resp.WriteU8(static_cast<uint8_t>(e.engine));
			resp.WriteU8(static_cast<uint8_t>(e.weapons));
			resp.WriteU8(static_cast<uint8_t>(e.mode));
			resp.WriteU8(static_cast<uint8_t>(e.arena));
			resp.WriteU8(e.activePlayers);
			resp.WriteU8(e.maxPlayers);
			resp.WriteU8(e.hasPassword ? 1u : 0u);
			resp.WriteString(e.serverName, 40);
		}
		SendTo(fromIpNet, fromPortNet, resp.Buffer().data(), resp.Size());
		break;
	}
	default:
		break;
	}
}

// ===========================================================================
// NetRoomBrokerClient
// ===========================================================================

NetRoomBrokerClient::NetRoomBrokerClient() = default;
NetRoomBrokerClient::~NetRoomBrokerClient() { Stop(); }

bool NetRoomBrokerClient::Start(uint16_t localPort)
{
	Stop();
	if(!EnsureBrokerSocketsReady())
		return false;

	NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, 0);
	if(s == kBadSocket)
		return false;

	sockaddr_in local{};
	local.sin_family = AF_INET;
	local.sin_addr.s_addr = htonl(INADDR_ANY);
	local.sin_port = htons(localPort);
	if(::bind(s, reinterpret_cast<const sockaddr *>(&local), sizeof(local)) != 0){
		CloseBrokerSocket(static_cast<intptr_t>(s));
		return false;
	}
	if(!SetBrokerNonBlocking(s)){
		CloseBrokerSocket(static_cast<intptr_t>(s));
		return false;
	}

	sockaddr_in bound{};
	socklen_t boundLen = sizeof(bound);
	if(::getsockname(s, reinterpret_cast<sockaddr *>(&bound), &boundLen) == 0)
		boundPort_ = ntohs(bound.sin_port);
	else
		boundPort_ = localPort;

	sock_ = static_cast<intptr_t>(s);
	socketValid_ = true;
	return true;
}

void NetRoomBrokerClient::Stop()
{
	if(socketValid_){
		CloseBrokerSocket(sock_);
		sock_ = -1;
		socketValid_ = false;
		boundPort_ = 0;
	}
	lastStun_ = StunReflexiveEndpoint{};
	lastRegisterAccepted_ = false;
	lastLookup_ = RoomLookupInfo{};
	punchHints_.clear();
	relayedFrames_.clear();
}

bool ResolveIpv4Address(const std::string &host, in_addr &outAddr)
{
	if(host.empty())
		return false;
	if(::inet_pton(AF_INET, host.c_str(), &outAddr) == 1)
		return true;
	addrinfo hints{};
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	addrinfo *res = nullptr;
	if(::getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || res == nullptr)
		return false;
	bool ok = false;
	for(addrinfo *p = res; p != nullptr; p = p->ai_next){
		if(p->ai_family == AF_INET && p->ai_addr != nullptr){
			outAddr = reinterpret_cast<const sockaddr_in *>(p->ai_addr)->sin_addr;
			ok = true;
			break;
		}
	}
	::freeaddrinfo(res);
	return ok;
}

bool NetRoomBrokerClient::SendPacket(const std::string &ip, uint16_t port, const std::vector<uint8_t> &buf)
{
	if(buf.empty() || ip.empty() || port == 0u)
		return false;
	if(rawSender_)
		return rawSender_(ip, port, buf.data(), buf.size());
	if(!socketValid_)
		return false;
	sockaddr_in dst{};
	dst.sin_family = AF_INET;
	dst.sin_port = htons(port);
	if(!ResolveIpv4Address(ip, dst.sin_addr))
		return false;
	const auto sent = ::sendto(
		static_cast<NativeSocket>(sock_),
		reinterpret_cast<const char *>(buf.data()),
		static_cast<int>(buf.size()),
		0,
		reinterpret_cast<const sockaddr *>(&dst),
		sizeof(dst));
	return sent == static_cast<decltype(sent)>(buf.size());
}

bool NetRoomBrokerClient::SendStunProbe(const std::string &brokerIp, uint16_t brokerPort, uint64_t txnId)
{
	ByteWriter w(24);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::RoomStunBindingRequest));
	w.WriteU64(txnId);
	return SendPacket(brokerIp, brokerPort, w.Buffer());
}

bool NetRoomBrokerClient::SendRegister(const std::string &brokerIp, uint16_t brokerPort,
                                       const LanDiscoveryBeacon &beacon,
                                       const std::array<uint8_t, 16> &hostToken,
                                       bool publicListed,
                                       bool hasPassword)
{
	ByteWriter w(144);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::RoomRegisterRequest));
	w.WriteString(NormalizeRoomCode(beacon.roomCode), 16);
	w.WriteBytes(hostToken.data(), hostToken.size());
	w.WriteU16(beacon.gamePort);
	w.WriteU8(static_cast<uint8_t>(beacon.hostTier));
	w.WriteU8(static_cast<uint8_t>(beacon.mode));
	w.WriteU8(static_cast<uint8_t>(beacon.arena));
	w.WriteU8(beacon.activePlayers);
	w.WriteU8(beacon.maxPlayers);
	w.WriteString(beacon.serverName, 40);
	const uint8_t regFlags = static_cast<uint8_t>((publicListed ? 1u : 0u) | (hasPassword ? 2u : 0u));
	w.WriteU8(regFlags);
	w.WriteU8(static_cast<uint8_t>(beacon.engine));
	w.WriteU8(static_cast<uint8_t>(beacon.weapons));
	return SendPacket(brokerIp, brokerPort, w.Buffer());
}

bool NetRoomBrokerClient::SendLookup(const std::string &brokerIp, uint16_t brokerPort,
                                     const std::string &roomCode, uint16_t clientLocalPort)
{
	ByteWriter w(32);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::RoomLookupRequest));
	w.WriteString(NormalizeRoomCode(roomCode), 16);
	w.WriteU16(clientLocalPort);
	return SendPacket(brokerIp, brokerPort, w.Buffer());
}

bool NetRoomBrokerClient::SendPublicRoomListRequest(const std::string &brokerIp, uint16_t brokerPort)
{
	ByteWriter w(8);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::RoomListRequest));
	return SendPacket(brokerIp, brokerPort, w.Buffer());
}

bool NetRoomBrokerClient::SendRelayToHost(const std::string &brokerIp, uint16_t brokerPort,
                                          const std::string &roomCode, uint64_t clientSlotToken,
                                          const uint8_t *data, size_t len)
{
	if(data == nullptr || len == 0 || len > kMaxSafeMtu)
		return false;
	ByteWriter w(32 + len);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::RoomRelayFrame));
	w.WriteString(NormalizeRoomCode(roomCode), 16);
	w.WriteU8(1u); // toHost
	w.WriteU64(clientSlotToken);
	w.WriteU16(static_cast<uint16_t>(len));
	w.WriteBytes(data, len);
	return SendPacket(brokerIp, brokerPort, w.Buffer());
}

bool NetRoomBrokerClient::SendRelayToClient(const std::string &brokerIp, uint16_t brokerPort,
                                            const std::string &roomCode, uint64_t clientSlotToken,
                                            const uint8_t *data, size_t len)
{
	if(data == nullptr || len == 0 || len > kMaxSafeMtu)
		return false;
	ByteWriter w(32 + len);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::RoomRelayFrame));
	w.WriteString(NormalizeRoomCode(roomCode), 16);
	w.WriteU8(0u); // toClient
	w.WriteU64(clientSlotToken);
	w.WriteU16(static_cast<uint16_t>(len));
	w.WriteBytes(data, len);
	return SendPacket(brokerIp, brokerPort, w.Buffer());
}

bool NetRoomBrokerClient::ProcessIncomingDatagram(const uint8_t *buf, size_t len)
{
	if(buf == nullptr || len < 5u)
		return false;
	ByteReader r(buf, len);
	uint32_t magic = 0;
	uint8_t ptypeRaw = 0;
	if(!r.ReadU32(magic) || magic != kProtocolMagic || !r.ReadU8(ptypeRaw))
		return false;

	switch(static_cast<PacketType>(ptypeRaw)){
	case PacketType::RoomStunBindingResponse: {
		StunReflexiveEndpoint ep{};
		if(r.ReadU64(ep.txnId) && r.ReadString(ep.publicIp, 40) && r.ReadU16(ep.publicPort)){
			ep.valid = true;
			lastStun_ = std::move(ep);
		}
		return true;
	}
	case PacketType::RoomRegisterAck: {
		uint8_t acc = 0;
		std::string code, pubIp;
		uint16_t pubPort = 0;
		if(r.ReadU8(acc) && r.ReadString(code, 16) && r.ReadString(pubIp, 40) && r.ReadU16(pubPort)){
			lastRegisterAccepted_ = (acc != 0);
			if(lastRegisterAccepted_){
				lastStun_.valid = true;
				lastStun_.publicIp = pubIp;
				lastStun_.publicPort = pubPort;
			}
		}
		return true;
	}
	case PacketType::RoomLookupResponse: {
		RoomLookupInfo info{};
		uint8_t foundRaw = 0;
		if(!r.ReadU8(foundRaw) || !r.ReadString(info.roomCode, 16))
			return false;
		info.received = true;
		info.found = (foundRaw != 0);
		if(info.found){
			uint8_t tierRaw = 0, modeRaw = 0, arenaRaw = 0;
			if(!r.ReadString(info.hostPublicIp, 40) || !r.ReadU16(info.hostPublicPort) ||
			   !r.ReadU16(info.hostLocalGamePort) || !r.ReadU16(info.relayPort) ||
			   !r.ReadU8(tierRaw) || !r.ReadU8(modeRaw) || !r.ReadU8(arenaRaw) ||
			   !r.ReadU8(info.activePlayers) || !r.ReadU8(info.maxPlayers) ||
			   !r.ReadString(info.serverName, 40))
				return false;
			info.hostTier = static_cast<HostTier>(tierRaw);
			info.mode = static_cast<GameModeId>(modeRaw);
			info.arena = static_cast<ArenaMapId>(arenaRaw);
		}
		lastLookup_ = std::move(info);
		return true;
	}
	case PacketType::RoomPunchHint: {
		RoomPunchHintInfo hint{};
		if(r.ReadString(hint.roomCode, 16) && r.ReadString(hint.clientPublicIp, 40) &&
		   r.ReadU16(hint.clientPublicPort)){
			if(punchHints_.size() < 32u)
				punchHints_.push_back(std::move(hint));
		}
		return true;
	}
	case PacketType::RoomRelayFrame: {
		RelayedDatagram d{};
		uint8_t fromHostRaw = 0;
		uint16_t payloadLen = 0;
		if(!r.ReadString(d.roomCode, 16) || !r.ReadU8(fromHostRaw) ||
		   !r.ReadU64(d.clientSlotToken) || !r.ReadU16(payloadLen))
			return false;
		if(payloadLen == 0 || payloadLen > kMaxSafeMtu || r.Remaining() < payloadLen)
			return false;
		d.fromHost = (fromHostRaw != 0);
		d.payload.resize(payloadLen);
		if(r.ReadBytes(d.payload.data(), payloadLen) && relayedFrames_.size() < 64u)
			relayedFrames_.push_back(std::move(d));
		return true;
	}
	case PacketType::RoomListResponse: {
		uint8_t count = 0;
		if(!r.ReadU8(count))
			return false;
		std::vector<PublicRoomListing> list;
		list.reserve(std::min<uint8_t>(count, 16u));
		for(uint8_t i = 0; i < count && i < 16u; ++i){
			PublicRoomListing item{};
			uint8_t tierRaw = 0, engRaw = 0, wepRaw = 0, modeRaw = 0, arenaRaw = 0, pwRaw = 0;
			if(!r.ReadString(item.roomCode, 16) || !r.ReadString(item.hostPublicIp, 40) ||
			   !r.ReadU16(item.hostPublicPort) || !r.ReadU16(item.hostLocalGamePort) ||
			   !r.ReadU8(tierRaw) || !r.ReadU8(engRaw) || !r.ReadU8(wepRaw) ||
			   !r.ReadU8(modeRaw) || !r.ReadU8(arenaRaw) ||
			   !r.ReadU8(item.activePlayers) || !r.ReadU8(item.maxPlayers) ||
			   !r.ReadU8(pwRaw) || !r.ReadString(item.serverName, 40))
				break;
			item.hostTier = static_cast<HostTier>(tierRaw);
			item.engine = (engRaw <= static_cast<uint8_t>(EngineVariant::Upstate))
				? static_cast<EngineVariant>(engRaw) : EngineVariant::Classic;
			item.weapons = (wepRaw <= static_cast<uint8_t>(WeaponTableVariant::TriPack3))
				? static_cast<WeaponTableVariant>(wepRaw) : WeaponTableVariant::StockGta3;
			item.mode = (modeRaw <= static_cast<uint8_t>(GameModeId::StoryCoop))
				? static_cast<GameModeId>(modeRaw) : GameModeId::FreeRoamCoop;
			item.arena = (arenaRaw <= static_cast<uint8_t>(kMaxArenaMapId))
				? static_cast<ArenaMapId>(arenaRaw) : ArenaMapId::LibertyCity;
			item.hasPassword = (pwRaw != 0u);
			list.push_back(std::move(item));
		}
		publicRooms_ = std::move(list);
		hasPublicRoomList_ = true;
		return true;
	}
	default:
		return false;
	}
}

int NetRoomBrokerClient::Poll(uint32_t /*nowMs*/)
{
	if(!socketValid_)
		return 0;

	int received = 0;
	uint8_t buf[1500]{};
	for(int i = 0; i < 64; ++i){
		sockaddr_in from{};
		socklen_t fromLen = sizeof(from);
		const auto n = ::recvfrom(
			static_cast<NativeSocket>(sock_),
			reinterpret_cast<char *>(buf),
			static_cast<int>(sizeof(buf)),
			0,
			reinterpret_cast<sockaddr *>(&from),
			&fromLen);
		if(n <= 0)
			break;
		if(ProcessIncomingDatagram(buf, static_cast<size_t>(n)))
			++received;
	}
	return received;
}

bool NetRoomBrokerClient::PopPunchHint(RoomPunchHintInfo &out)
{
	if(punchHints_.empty())
		return false;
	out = std::move(punchHints_.front());
	punchHints_.pop_front();
	return true;
}

bool NetRoomBrokerClient::PopRelayedFrame(RelayedDatagram &out)
{
	if(relayedFrames_.empty())
		return false;
	out = std::move(relayedFrames_.front());
	relayedFrames_.pop_front();
	return true;
}

namespace {

// Wire framing inside RoomRelayFrame payload:
//   [0xA9, 0x56, kind(0=unrel,1=connect,2=disconnect,3=relData,4=relAck), channel, ...]
// For kind==3 (relData): [seqLo, seqHi, payload...]
// For kind==4 (relAck):  [seqLo, seqHi]
constexpr uint8_t kRelayMagic0 = 0xA9u;
constexpr uint8_t kRelayMagic1 = 0x56u;
constexpr uint8_t kRelayKindUnrel = 0u;
constexpr uint8_t kRelayKindConnect = 1u;
constexpr uint8_t kRelayKindDisconnect = 2u;
constexpr uint8_t kRelayKindRelData = 3u;
constexpr uint8_t kRelayKindRelAck = 4u;
constexpr uint32_t kRelayRetransmitMs = 220u;
constexpr uint8_t kRelayMaxRetries = 28u;

inline bool IsReliableRelayChannel(Channel ch)
{
	return ch == Channel::Control || ch == Channel::Events;
}

struct RelayPeerArqState {
	struct PendingRel {
		uint16_t seq = 0;
		Channel ch = Channel::Control;
		std::vector<uint8_t> frame;
		uint32_t lastSentMs = 0;
		uint8_t retries = 0;
	};
	uint16_t nextTxSeq = 1u;
	uint16_t highestRxSeq = 0u;
	uint64_t rxWindowBits = 0u;
	bool hasRxSeq = false;
	std::deque<PendingRel> pending;

	void Reset()
	{
		nextTxSeq = 1u;
		highestRxSeq = 0u;
		rxWindowBits = 0u;
		hasRxSeq = false;
		pending.clear();
	}

	// Returns true if this reliable sequence number has not been seen before.
	bool AcceptRxSeq(uint16_t seq)
	{
		if(!hasRxSeq){
			hasRxSeq = true;
			highestRxSeq = seq;
			rxWindowBits = 1ull;
			return true;
		}
		const int16_t diff = static_cast<int16_t>(seq - highestRxSeq);
		if(diff > 0){
			const uint16_t shift = static_cast<uint16_t>(diff);
			rxWindowBits = (shift >= 64u) ? 1ull : ((rxWindowBits << shift) | 1ull);
			highestRxSeq = seq;
			return true;
		}
		const uint16_t age = static_cast<uint16_t>(-diff);
		if(age >= 64u)
			return false;
		const uint64_t mask = (1ull << age);
		if((rxWindowBits & mask) != 0ull)
			return false;
		rxWindowBits |= mask;
		return true;
	}

	void OnAck(uint16_t seq)
	{
		for(auto it = pending.begin(); it != pending.end(); ++it){
			if(it->seq == seq){
				pending.erase(it);
				return;
			}
		}
	}
};

class BrokerRelayTransport final : public INetTransport {
public:
	BrokerRelayTransport(std::string brokerIp, uint16_t brokerPort, std::string roomCode,
	                     uint64_t clientSlotToken, const LanDiscoveryBeacon *hostBeacon,
	                     const std::array<uint8_t, 16> *hostToken)
		: brokerIp_(std::move(brokerIp)),
		  brokerPort_(brokerPort),
		  roomCode_(NormalizeRoomCode(roomCode)),
		  clientSlotToken_(clientSlotToken ? clientSlotToken : 0x52454C4159000001ull)
	{
		if(hostBeacon != nullptr){
			hostBeacon_ = *hostBeacon;
			hasHostBeacon_ = true;
		}
		if(hostToken != nullptr)
			hostToken_ = *hostToken;
	}

	~BrokerRelayTransport() override { Shutdown(); }

	bool BindServer(uint16_t port, uint8_t maxPeers) override
	{
		Shutdown();
		if(!brokerClient_.Start(port))
			return false;
		isServer_ = true;
		maxPeers_ = maxPeers;
		if(!hasHostBeacon_){
			hostBeacon_.roomCode = roomCode_;
			hostBeacon_.gamePort = brokerClient_.BoundPort();
			hostBeacon_.maxPlayers = maxPeers;
		}else{
			hostBeacon_.roomCode = roomCode_;
		}
		lastRegisterMs_ = 0u;
		brokerClient_.SendRegister(brokerIp_, brokerPort_, hostBeacon_, hostToken_);
		return true;
	}

	bool ConnectClient(const std::string &/*host*/, uint16_t /*port*/) override
	{
		Shutdown();
		if(!brokerClient_.Start(0u))
			return false;
		isServer_ = false;
		pendingClientConnect_ = true;
		clientArq_.Reset();
		// Send lightweight relay hello so host emits TransportEvent::Connected immediately.
		uint8_t hello[4] = { kRelayMagic0, kRelayMagic1, kRelayKindConnect, static_cast<uint8_t>(Channel::Control) };
		brokerClient_.SendRelayToHost(brokerIp_, brokerPort_, roomCode_, clientSlotToken_, hello, sizeof(hello));
		return true;
	}

	void Disconnect(PeerHandle peer) override
	{
		if(!brokerClient_.IsRunning())
			return;
		uint8_t bye[4] = { kRelayMagic0, kRelayMagic1, kRelayKindDisconnect, static_cast<uint8_t>(Channel::Control) };
		if(isServer_){
			auto it = handleToSlot_.find(peer);
			if(it != handleToSlot_.end()){
				brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, it->second, bye, sizeof(bye));
				slotToHandle_.erase(it->second);
				handleToSlot_.erase(it);
				peerArq_.erase(peer);
			}
		}else{
			brokerClient_.SendRelayToHost(brokerIp_, brokerPort_, roomCode_, clientSlotToken_, bye, sizeof(bye));
			clientArq_.Reset();
		}
	}

	void Shutdown() override
	{
		brokerClient_.Stop();
		slotToHandle_.clear();
		handleToSlot_.clear();
		peerArq_.clear();
		clientArq_.Reset();
		pendingClientConnect_ = false;
		isServer_ = false;
	}

	bool Send(PeerHandle peer, Channel channel, const uint8_t *data, size_t size) override
	{
		if(!brokerClient_.IsRunning() || data == nullptr || size == 0u || size + 6u > kMaxSafeMtu)
			return false;
		const bool reliable = IsReliableRelayChannel(channel);
		std::vector<uint8_t> frame;
		uint16_t relSeq = 0u;
		RelayPeerArqState *arq = nullptr;
		if(reliable){
			arq = isServer_ ? &peerArq_[peer] : &clientArq_;
			relSeq = arq->nextTxSeq++;
			if(relSeq == 0u) relSeq = arq->nextTxSeq++;
			frame.reserve(6u + size);
			frame.push_back(kRelayMagic0);
			frame.push_back(kRelayMagic1);
			frame.push_back(kRelayKindRelData);
			frame.push_back(static_cast<uint8_t>(channel));
			frame.push_back(static_cast<uint8_t>(relSeq & 0xFFu));
			frame.push_back(static_cast<uint8_t>((relSeq >> 8u) & 0xFFu));
			frame.insert(frame.end(), data, data + size);
		}else{
			frame.reserve(4u + size);
			frame.push_back(kRelayMagic0);
			frame.push_back(kRelayMagic1);
			frame.push_back(kRelayKindUnrel);
			frame.push_back(static_cast<uint8_t>(channel));
			frame.insert(frame.end(), data, data + size);
		}

		bool ok = false;
		if(isServer_){
			auto it = handleToSlot_.find(peer);
			if(it == handleToSlot_.end())
				return false;
			ok = brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, it->second, frame.data(), frame.size());
		}else{
			ok = brokerClient_.SendRelayToHost(brokerIp_, brokerPort_, roomCode_, clientSlotToken_, frame.data(), frame.size());
		}
		if(ok){
			stats_.packetsSent += 1u;
			stats_.bytesSent += frame.size() + 32u;
			if(reliable && arq != nullptr){
				if(arq->pending.size() >= 128u)
					arq->pending.pop_front();
				arq->pending.push_back({ relSeq, channel, std::move(frame), lastNowMs_, 0u });
			}
		}
		return ok;
	}

	void Poll(uint32_t nowMs, std::vector<TransportEvent> &outEvents) override
	{
		outEvents.clear();
		lastNowMs_ = nowMs;
		if(!brokerClient_.IsRunning())
			return;
		if(isServer_ && (lastRegisterMs_ == 0u || nowMs - lastRegisterMs_ >= 5000u)){
			lastRegisterMs_ = nowMs;
			brokerClient_.SendRegister(brokerIp_, brokerPort_, hostBeacon_, hostToken_);
		}
		if(!isServer_ && pendingClientConnect_){
			pendingClientConnect_ = false;
			outEvents.push_back({ TransportEvent::Type::Connected, 1u, Channel::Control, {} });
		}

		// Retransmit unacked reliable frames every kRelayRetransmitMs.
		auto pumpRetransmits = [&](RelayPeerArqState &arq, uint64_t slotToken, bool toClient) {
			for(auto it = arq.pending.begin(); it != arq.pending.end(); ){
				if(nowMs >= it->lastSentMs && (nowMs - it->lastSentMs) >= kRelayRetransmitMs){
					if(it->retries >= kRelayMaxRetries){
						it = arq.pending.erase(it);
						continue;
					}
					it->lastSentMs = nowMs;
					++it->retries;
					if(toClient)
						brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, slotToken, it->frame.data(), it->frame.size());
					else
						brokerClient_.SendRelayToHost(brokerIp_, brokerPort_, roomCode_, slotToken, it->frame.data(), it->frame.size());
					stats_.packetsSent += 1u;
					stats_.bytesSent += it->frame.size() + 32u;
				}
				++it;
			}
		};
		if(isServer_){
			for(auto &kv : peerArq_){
				auto sit = handleToSlot_.find(kv.first);
				if(sit != handleToSlot_.end())
					pumpRetransmits(kv.second, sit->second, true);
			}
		}else{
			pumpRetransmits(clientArq_, clientSlotToken_, false);
		}

		brokerClient_.Poll(nowMs);
		RelayedDatagram dg{};
		while(brokerClient_.PopRelayedFrame(dg)){
			if(dg.payload.size() < 4u || dg.payload[0] != kRelayMagic0 || dg.payload[1] != kRelayMagic1)
				continue;
			const uint8_t kind = dg.payload[2];
			const Channel ch = dg.payload[3] < static_cast<uint8_t>(Channel::Count)
				? static_cast<Channel>(dg.payload[3])
				: Channel::Control;
			stats_.packetsReceived += 1u;
			stats_.bytesReceived += dg.payload.size() + 32u;

			if(isServer_){
				if(dg.fromHost) continue;
				auto sit = slotToHandle_.find(dg.clientSlotToken);
				PeerHandle h = kInvalidPeerHandle;
				if(sit == slotToHandle_.end()){
					if(kind == kRelayKindDisconnect || slotToHandle_.size() >= maxPeers_)
						continue;
					h = nextPeerHandle_++;
					slotToHandle_[dg.clientSlotToken] = h;
					handleToSlot_[h] = dg.clientSlotToken;
					peerArq_[h].Reset();
					outEvents.push_back({ TransportEvent::Type::Connected, h, Channel::Control, {} });
				}else{
					h = sit->second;
				}
				if(kind == kRelayKindDisconnect){
					slotToHandle_.erase(dg.clientSlotToken);
					handleToSlot_.erase(h);
					peerArq_.erase(h);
					outEvents.push_back({ TransportEvent::Type::Disconnected, h, Channel::Control, {} });
				}else if(kind == kRelayKindRelAck && dg.payload.size() >= 6u){
					const uint16_t ackSeq = static_cast<uint16_t>(dg.payload[4]) |
					                        (static_cast<uint16_t>(dg.payload[5]) << 8u);
					peerArq_[h].OnAck(ackSeq);
				}else if(kind == kRelayKindRelData && dg.payload.size() > 6u){
					const uint16_t seq = static_cast<uint16_t>(dg.payload[4]) |
					                     (static_cast<uint16_t>(dg.payload[5]) << 8u);
					uint8_t ack[6] = { kRelayMagic0, kRelayMagic1, kRelayKindRelAck, dg.payload[3], dg.payload[4], dg.payload[5] };
					brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, dg.clientSlotToken, ack, sizeof(ack));
					if(peerArq_[h].AcceptRxSeq(seq)){
						std::vector<uint8_t> body(dg.payload.begin() + 6, dg.payload.end());
						outEvents.push_back({ TransportEvent::Type::Packet, h, ch, std::move(body) });
					}
				}else if(kind == kRelayKindUnrel && dg.payload.size() > 4u){
					std::vector<uint8_t> body(dg.payload.begin() + 4, dg.payload.end());
					outEvents.push_back({ TransportEvent::Type::Packet, h, ch, std::move(body) });
				}
			}else{
				if(!dg.fromHost || dg.clientSlotToken != clientSlotToken_) continue;
				if(kind == kRelayKindDisconnect){
					outEvents.push_back({ TransportEvent::Type::Disconnected, 1u, Channel::Control, {} });
				}else if(kind == kRelayKindRelAck && dg.payload.size() >= 6u){
					const uint16_t ackSeq = static_cast<uint16_t>(dg.payload[4]) |
					                        (static_cast<uint16_t>(dg.payload[5]) << 8u);
					clientArq_.OnAck(ackSeq);
				}else if(kind == kRelayKindRelData && dg.payload.size() > 6u){
					const uint16_t seq = static_cast<uint16_t>(dg.payload[4]) |
					                     (static_cast<uint16_t>(dg.payload[5]) << 8u);
					uint8_t ack[6] = { kRelayMagic0, kRelayMagic1, kRelayKindRelAck, dg.payload[3], dg.payload[4], dg.payload[5] };
					brokerClient_.SendRelayToHost(brokerIp_, brokerPort_, roomCode_, clientSlotToken_, ack, sizeof(ack));
					if(clientArq_.AcceptRxSeq(seq)){
						std::vector<uint8_t> body(dg.payload.begin() + 6, dg.payload.end());
						outEvents.push_back({ TransportEvent::Type::Packet, 1u, ch, std::move(body) });
					}
				}else if(kind == kRelayKindUnrel && dg.payload.size() > 4u){
					std::vector<uint8_t> body(dg.payload.begin() + 4, dg.payload.end());
					outEvents.push_back({ TransportEvent::Type::Packet, 1u, ch, std::move(body) });
				}
			}
		}
	}

	uint16_t LocalBoundPort() const override { return brokerClient_.BoundPort(); }
	TransportStats GetStats() const override { return stats_; }
	std::string GetPeerRemoteIp(PeerHandle peer) const override
	{
		if(isServer_){
			auto it = handleToSlot_.find(peer);
			if(it != handleToSlot_.end())
				return "relay:" + std::to_string(it->second);
		}
		return "relay:" + brokerIp_;
	}

private:
	std::string brokerIp_;
	uint16_t brokerPort_ = kDefaultBrokerPort;
	std::string roomCode_;
	uint64_t clientSlotToken_ = 0;
	LanDiscoveryBeacon hostBeacon_{};
	bool hasHostBeacon_ = false;
	std::array<uint8_t, 16> hostToken_{};
	NetRoomBrokerClient brokerClient_;
	bool isServer_ = false;
	uint8_t maxPeers_ = 16;
	bool pendingClientConnect_ = false;
	uint32_t lastRegisterMs_ = 0u;
	uint32_t lastNowMs_ = 0u;
	PeerHandle nextPeerHandle_ = 1u;
	std::unordered_map<uint64_t, PeerHandle> slotToHandle_;
	std::unordered_map<PeerHandle, uint64_t> handleToSlot_;
	std::unordered_map<PeerHandle, RelayPeerArqState> peerArq_;
	RelayPeerArqState clientArq_{};
	TransportStats stats_{};
};

// Hybrid Host Transport: serves direct ENet peers (< 0x80000000) AND reliable broker-relayed
// peers (>= 0x80000001) simultaneously on the single ENet UDP socket!
class HybridEnetRelayTransport final : public INetTransport {
public:
	static constexpr PeerHandle kRelayHandleBase = 0x80000001u;

	HybridEnetRelayTransport(std::unique_ptr<INetTransport> enetPrimary,
	                         std::string brokerIp, uint16_t brokerPort, std::string roomCode,
	                         LanDiscoveryBeacon hostBeacon, std::array<uint8_t, 16> hostToken)
		: primary_(std::move(enetPrimary)),
		  brokerIp_(std::move(brokerIp)),
		  brokerPort_(brokerPort),
		  roomCode_(NormalizeRoomCode(roomCode)),
		  hostBeacon_(std::move(hostBeacon)),
		  hostToken_(hostToken)
	{
		hostBeacon_.roomCode = roomCode_;
		brokerClient_.SetRawSender([this](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
			return primary_ && primary_->SendRawDatagram(ip, p, data, len);
		});
	}

	~HybridEnetRelayTransport() override { Shutdown(); }

	bool BindServer(uint16_t port, uint8_t maxPeers) override
	{
		if(!primary_ || !primary_->BindServer(port, maxPeers))
			return false;
		maxPeers_ = maxPeers;
		hostBeacon_.gamePort = primary_->LocalBoundPort();
		lastRegisterMs_ = 0u;
		if(!brokerIp_.empty() && !roomCode_.empty())
			brokerClient_.SendRegister(brokerIp_, brokerPort_, hostBeacon_, hostToken_);
		return true;
	}

	bool ConnectClient(const std::string &host, uint16_t port) override
	{
		return primary_ && primary_->ConnectClient(host, port);
	}

	void Disconnect(PeerHandle peer) override
	{
		if(peer >= kRelayHandleBase){
			auto it = handleToSlot_.find(peer);
			if(it != handleToSlot_.end()){
				uint8_t bye[4] = { kRelayMagic0, kRelayMagic1, kRelayKindDisconnect, static_cast<uint8_t>(Channel::Control) };
				brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, it->second, bye, sizeof(bye));
				slotToHandle_.erase(it->second);
				handleToSlot_.erase(it);
				peerArq_.erase(peer);
			}
			return;
		}
		if(primary_)
			primary_->Disconnect(peer);
	}

	void Shutdown() override
	{
		slotToHandle_.clear();
		handleToSlot_.clear();
		peerArq_.clear();
		passthroughRaw_.clear();
		if(primary_)
			primary_->Shutdown();
	}

	bool Send(PeerHandle peer, Channel channel, const uint8_t *data, size_t size) override
	{
		if(peer < kRelayHandleBase)
			return primary_ && primary_->Send(peer, channel, data, size);
		if(data == nullptr || size == 0u || size + 6u > kMaxSafeMtu)
			return false;
		auto it = handleToSlot_.find(peer);
		if(it == handleToSlot_.end())
			return false;
		const bool reliable = IsReliableRelayChannel(channel);
		std::vector<uint8_t> frame;
		uint16_t relSeq = 0u;
		RelayPeerArqState *arq = nullptr;
		if(reliable){
			arq = &peerArq_[peer];
			relSeq = arq->nextTxSeq++;
			if(relSeq == 0u) relSeq = arq->nextTxSeq++;
			frame.reserve(6u + size);
			frame.push_back(kRelayMagic0);
			frame.push_back(kRelayMagic1);
			frame.push_back(kRelayKindRelData);
			frame.push_back(static_cast<uint8_t>(channel));
			frame.push_back(static_cast<uint8_t>(relSeq & 0xFFu));
			frame.push_back(static_cast<uint8_t>((relSeq >> 8u) & 0xFFu));
			frame.insert(frame.end(), data, data + size);
		}else{
			frame.reserve(4u + size);
			frame.push_back(kRelayMagic0);
			frame.push_back(kRelayMagic1);
			frame.push_back(kRelayKindUnrel);
			frame.push_back(static_cast<uint8_t>(channel));
			frame.insert(frame.end(), data, data + size);
		}
		const bool ok = brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, it->second, frame.data(), frame.size());
		if(ok){
			relayStats_.packetsSent += 1u;
			relayStats_.bytesSent += frame.size() + 32u;
			if(reliable && arq != nullptr){
				if(arq->pending.size() >= 128u) arq->pending.pop_front();
				arq->pending.push_back({ relSeq, channel, std::move(frame), lastNowMs_, 0u });
			}
		}
		return ok;
	}

	void Flush() override
	{
		if(primary_) primary_->Flush();
	}

	void Poll(uint32_t nowMs, std::vector<TransportEvent> &outEvents) override
	{
		outEvents.clear();
		lastNowMs_ = nowMs;
		if(!primary_)
			return;
		primary_->Poll(nowMs, outEvents);

		// Retransmit pending reliable relay frames.
		for(auto &kv : peerArq_){
			auto sit = handleToSlot_.find(kv.first);
			if(sit == handleToSlot_.end()) continue;
			for(auto it = kv.second.pending.begin(); it != kv.second.pending.end(); ){
				if(nowMs >= it->lastSentMs && (nowMs - it->lastSentMs) >= kRelayRetransmitMs){
					if(it->retries >= kRelayMaxRetries){
						it = kv.second.pending.erase(it);
						continue;
					}
					it->lastSentMs = nowMs;
					++it->retries;
					brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, sit->second, it->frame.data(), it->frame.size());
					relayStats_.packetsSent += 1u;
					relayStats_.bytesSent += it->frame.size() + 32u;
				}
				++it;
			}
		}

		// Demux intercepted raw datagrams on the ENet socket: RoomRelayFrame is handled here,
		// while RoomRegisterAck / RoomPunchHint are forwarded to passthroughRaw_ for callers!
		RawDatagram raw{};
		while(primary_->PopInterceptedRawDatagram(raw)){
			if(raw.data.size() >= 5u && raw.data[4] == static_cast<uint8_t>(PacketType::RoomRelayFrame)){
				brokerClient_.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			}else{
				if(passthroughRaw_.size() < 64u)
					passthroughRaw_.push_back(std::move(raw));
			}
		}

		RelayedDatagram dg{};
		while(brokerClient_.PopRelayedFrame(dg)){
			if(dg.fromHost || dg.payload.size() < 4u ||
			   dg.payload[0] != kRelayMagic0 || dg.payload[1] != kRelayMagic1)
				continue;
			if(roomCode_.empty() && !dg.roomCode.empty())
				roomCode_ = NormalizeRoomCode(dg.roomCode);
			const uint8_t kind = dg.payload[2];
			const Channel ch = dg.payload[3] < static_cast<uint8_t>(Channel::Count)
				? static_cast<Channel>(dg.payload[3])
				: Channel::Control;
			relayStats_.packetsReceived += 1u;
			relayStats_.bytesReceived += dg.payload.size() + 32u;

			auto sit = slotToHandle_.find(dg.clientSlotToken);
			PeerHandle h = kInvalidPeerHandle;
			if(sit == slotToHandle_.end()){
				if(kind == kRelayKindDisconnect || slotToHandle_.size() >= maxPeers_)
					continue;
				h = nextRelayHandle_++;
				slotToHandle_[dg.clientSlotToken] = h;
				handleToSlot_[h] = dg.clientSlotToken;
				peerArq_[h].Reset();
				outEvents.push_back({ TransportEvent::Type::Connected, h, Channel::Control, {} });
			}else{
				h = sit->second;
			}
			if(kind == kRelayKindDisconnect){
				slotToHandle_.erase(dg.clientSlotToken);
				handleToSlot_.erase(h);
				peerArq_.erase(h);
				outEvents.push_back({ TransportEvent::Type::Disconnected, h, Channel::Control, {} });
			}else if(kind == kRelayKindRelAck && dg.payload.size() >= 6u){
				const uint16_t ackSeq = static_cast<uint16_t>(dg.payload[4]) |
				                        (static_cast<uint16_t>(dg.payload[5]) << 8u);
				peerArq_[h].OnAck(ackSeq);
			}else if(kind == kRelayKindRelData && dg.payload.size() > 6u){
				const uint16_t seq = static_cast<uint16_t>(dg.payload[4]) |
				                     (static_cast<uint16_t>(dg.payload[5]) << 8u);
				uint8_t ack[6] = { kRelayMagic0, kRelayMagic1, kRelayKindRelAck, dg.payload[3], dg.payload[4], dg.payload[5] };
				brokerClient_.SendRelayToClient(brokerIp_, brokerPort_, roomCode_, dg.clientSlotToken, ack, sizeof(ack));
				if(peerArq_[h].AcceptRxSeq(seq)){
					std::vector<uint8_t> body(dg.payload.begin() + 6, dg.payload.end());
					outEvents.push_back({ TransportEvent::Type::Packet, h, ch, std::move(body) });
				}
			}else if(kind == kRelayKindUnrel && dg.payload.size() > 4u){
				std::vector<uint8_t> body(dg.payload.begin() + 4, dg.payload.end());
				outEvents.push_back({ TransportEvent::Type::Packet, h, ch, std::move(body) });
			}
		}
	}

	uint16_t LocalBoundPort() const override { return primary_ ? primary_->LocalBoundPort() : 0u; }
	TransportStats GetStats() const override
	{
		TransportStats s = primary_ ? primary_->GetStats() : TransportStats{};
		s.bytesSent += relayStats_.bytesSent;
		s.bytesReceived += relayStats_.bytesReceived;
		s.packetsSent += relayStats_.packetsSent;
		s.packetsReceived += relayStats_.packetsReceived;
		return s;
	}
	bool SendRawPunchDatagram(const std::string &ip, uint16_t port) override
	{
		return primary_ && primary_->SendRawPunchDatagram(ip, port);
	}
	bool SendRawDatagram(const std::string &host, uint16_t port, const uint8_t *data, size_t len) override
	{
		return primary_ && primary_->SendRawDatagram(host, port, data, len);
	}
	bool PopInterceptedRawDatagram(RawDatagram &out) override
	{
		if(!passthroughRaw_.empty()){
			out = std::move(passthroughRaw_.front());
			passthroughRaw_.pop_front();
			return true;
		}
		return primary_ && primary_->PopInterceptedRawDatagram(out);
	}
	std::string GetPeerRemoteIp(PeerHandle peer) const override
	{
		if(peer >= kRelayHandleBase){
			auto it = handleToSlot_.find(peer);
			if(it != handleToSlot_.end())
				return "relay:" + std::to_string(it->second);
			return "relay:" + brokerIp_;
		}
		return primary_ ? primary_->GetPeerRemoteIp(peer) : std::string{};
	}

private:
	std::unique_ptr<INetTransport> primary_;
	std::string brokerIp_;
	uint16_t brokerPort_ = kDefaultBrokerPort;
	std::string roomCode_;
	LanDiscoveryBeacon hostBeacon_{};
	std::array<uint8_t, 16> hostToken_{};
	NetRoomBrokerClient brokerClient_;
	uint8_t maxPeers_ = 16;
	uint32_t lastRegisterMs_ = 0u;
	uint32_t lastNowMs_ = 0u;
	PeerHandle nextRelayHandle_ = kRelayHandleBase;
	std::unordered_map<uint64_t, PeerHandle> slotToHandle_;
	std::unordered_map<PeerHandle, uint64_t> handleToSlot_;
	std::unordered_map<PeerHandle, RelayPeerArqState> peerArq_;
	std::deque<RawDatagram> passthroughRaw_;
	TransportStats relayStats_{};
};

} // namespace

std::unique_ptr<INetTransport> CreateBrokerRelayTransport(
	const std::string &brokerIp,
	uint16_t brokerPort,
	const std::string &roomCode,
	uint64_t clientSlotToken,
	const LanDiscoveryBeacon *hostBeacon,
	const std::array<uint8_t, 16> *hostToken)
{
	return std::make_unique<BrokerRelayTransport>(
		brokerIp, brokerPort, roomCode, clientSlotToken, hostBeacon, hostToken);
}

std::unique_ptr<INetTransport> CreateHybridEnetRelayTransport(
	std::unique_ptr<INetTransport> enetPrimary,
	const std::string &brokerIp,
	uint16_t brokerPort,
	const std::string &roomCode,
	const LanDiscoveryBeacon &hostBeacon,
	const std::array<uint8_t, 16> &hostToken)
{
	return std::make_unique<HybridEnetRelayTransport>(
		std::move(enetPrimary), brokerIp, brokerPort, roomCode, hostBeacon, hostToken);
}

} // namespace lcvr::net
