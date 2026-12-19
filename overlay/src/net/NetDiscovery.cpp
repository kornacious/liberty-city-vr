#include "NetDiscovery.h"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lcvr::net {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kBadSocket = INVALID_SOCKET;

bool EnsureSocketsReady()
{
	static bool initialized = []() {
		WSADATA wsa{};
		return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
	}();
	return initialized;
}

void CloseNativeSocket(intptr_t s)
{
	if(s != static_cast<intptr_t>(kBadSocket))
		closesocket(static_cast<NativeSocket>(s));
}

bool SetNonBlocking(NativeSocket s)
{
	u_long mode = 1;
	return ioctlsocket(s, FIONBIO, &mode) == 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket kBadSocket = -1;

bool EnsureSocketsReady() { return true; }

void CloseNativeSocket(intptr_t s)
{
	if(s >= 0)
		::close(static_cast<int>(s));
}

bool SetNonBlocking(NativeSocket s)
{
	const int flags = fcntl(s, F_GETFL, 0);
	if(flags < 0) return false;
	return fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

bool IsQueryPacket(const uint8_t *buf, size_t len)
{
	ByteReader r(buf, len);
	uint32_t magic = 0;
	uint8_t ptype = 0;
	return r.ReadU32(magic) && magic == kProtocolMagic &&
	       r.ReadU8(ptype) && ptype == static_cast<uint8_t>(PacketType::DiscoveryQuery);
}

} // namespace

// ===========================================================================
// LanDiscoveryResponder
// ===========================================================================

LanDiscoveryResponder::LanDiscoveryResponder() = default;
LanDiscoveryResponder::~LanDiscoveryResponder() { Stop(); }

bool LanDiscoveryResponder::Start(uint16_t discoveryPort)
{
	Stop();
	if(!EnsureSocketsReady())
		return false;

	NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, 0);
	if(s == kBadSocket)
		return false;

	int reuse = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
	int bcast = 1;
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&bcast), sizeof(bcast));

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	addr.sin_port = htons(discoveryPort);

	if(::bind(s, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0){
		CloseNativeSocket(static_cast<intptr_t>(s));
		return false;
	}
	if(!SetNonBlocking(s)){
		CloseNativeSocket(static_cast<intptr_t>(s));
		return false;
	}

	sockaddr_in bound{};
	socklen_t boundLen = sizeof(bound);
	if(::getsockname(s, reinterpret_cast<sockaddr *>(&bound), &boundLen) == 0)
		boundPort_ = ntohs(bound.sin_port);
	else
		boundPort_ = discoveryPort;

	sock_ = static_cast<intptr_t>(s);
	socketValid_ = true;
	return true;
}

void LanDiscoveryResponder::Stop()
{
	if(socketValid_){
		CloseNativeSocket(sock_);
		sock_ = -1;
		socketValid_ = false;
		boundPort_ = 0;
	}
}

int LanDiscoveryResponder::PollAndRespond(const LanDiscoveryBeacon &currentBeacon)
{
	if(!socketValid_)
		return 0;

	int handled = 0;
	uint8_t buf[256]{};
	for(int i = 0; i < 16; ++i){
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

		if(!IsQueryPacket(buf, static_cast<size_t>(n)))
			continue;

		ByteWriter reply(128);
		currentBeacon.Encode(reply);
		::sendto(
			static_cast<NativeSocket>(sock_),
			reinterpret_cast<const char *>(reply.Buffer().data()),
			static_cast<int>(reply.Size()),
			0,
			reinterpret_cast<const sockaddr *>(&from),
			fromLen);
		++handled;
	}
	return handled;
}

// ===========================================================================
// LanDiscoveryScanner
// ===========================================================================

LanDiscoveryScanner::LanDiscoveryScanner() = default;
LanDiscoveryScanner::~LanDiscoveryScanner() { Stop(); }

bool LanDiscoveryScanner::Start()
{
	Stop();
	if(!EnsureSocketsReady())
		return false;

	NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, 0);
	if(s == kBadSocket)
		return false;

	int bcast = 1;
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&bcast), sizeof(bcast));

	sockaddr_in local{};
	local.sin_family = AF_INET;
	local.sin_addr.s_addr = htonl(INADDR_ANY);
	local.sin_port = 0;
	if(::bind(s, reinterpret_cast<const sockaddr *>(&local), sizeof(local)) != 0){
		CloseNativeSocket(static_cast<intptr_t>(s));
		return false;
	}
	if(!SetNonBlocking(s)){
		CloseNativeSocket(static_cast<intptr_t>(s));
		return false;
	}

	sock_ = static_cast<intptr_t>(s);
	socketValid_ = true;
	return true;
}

void LanDiscoveryScanner::Stop()
{
	if(socketValid_){
		CloseNativeSocket(sock_);
		sock_ = -1;
		socketValid_ = false;
	}
	servers_.clear();
}

bool LanDiscoveryScanner::SendQuery(uint16_t targetPort, const std::string &targetHost)
{
	if(!socketValid_)
		return false;

	sockaddr_in dst{};
	dst.sin_family = AF_INET;
	dst.sin_port = htons(targetPort);
	if(::inet_pton(AF_INET, targetHost.c_str(), &dst.sin_addr) != 1)
		return false;

	ByteWriter q(16);
	q.WriteU32(kProtocolMagic);
	q.WriteU8(static_cast<uint8_t>(PacketType::DiscoveryQuery));
	q.WriteU16(kProtocolVersion);

	const auto sent = ::sendto(
		static_cast<NativeSocket>(sock_),
		reinterpret_cast<const char *>(q.Buffer().data()),
		static_cast<int>(q.Size()),
		0,
		reinterpret_cast<const sockaddr *>(&dst),
		sizeof(dst));
	return sent == static_cast<decltype(sent)>(q.Size());
}

void LanDiscoveryScanner::Poll(uint32_t nowMs, uint32_t ttlMs)
{
	if(!socketValid_)
		return;

	uint8_t buf[512]{};
	for(int i = 0; i < 32; ++i){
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

		LanDiscoveryBeacon beacon{};
		ByteReader r(buf, static_cast<size_t>(n));
		if(!beacon.Decode(r))
			continue;

		char ipBuf[INET_ADDRSTRLEN]{};
		if(::inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf)) == nullptr)
			continue;
		const std::string ipStr(ipBuf);

		bool updated = false;
		for(auto &entry : servers_){
			if(entry.hostIp == ipStr && entry.beacon.gamePort == beacon.gamePort){
				entry.beacon = beacon;
				entry.lastSeenMs = nowMs;
				updated = true;
				break;
			}
		}
		if(!updated && servers_.size() < 32){
			servers_.push_back({ ipStr, beacon, nowMs });
		}
	}

	servers_.erase(
		std::remove_if(servers_.begin(), servers_.end(), [&](const DiscoveredLanServer &s) {
			return nowMs >= s.lastSeenMs && (nowMs - s.lastSeenMs) > ttlMs;
		}),
		servers_.end());
}

} // namespace lcvr::net
