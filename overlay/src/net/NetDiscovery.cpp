#include "NetDiscovery.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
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

constexpr const char *kLanDiscoveryMulticastGroup = "239.255.76.67";

struct LocalIpv4Subnet {
	uint32_t ipHostOrder = 0;
	uint32_t maskHostOrder = 0xFFFFFF00u;
	uint32_t bcastHostOrder = 0;
};

bool IsUsableLanIpv4(uint32_t ipHost)
{
	const uint8_t a = static_cast<uint8_t>((ipHost >> 24) & 0xFFu);
	const uint8_t b = static_cast<uint8_t>((ipHost >> 16) & 0xFFu);
	if(a == 0u || a == 127u || a >= 224u)
		return false;
	if(a == 169u && b == 254u)
		return false; // Link-local APIPA
	return true;
}

std::string Ipv4HostToString(uint32_t ipHost)
{
	in_addr addr{};
	addr.s_addr = htonl(ipHost);
	char buf[INET_ADDRSTRLEN]{};
	if(::inet_ntop(AF_INET, &addr, buf, sizeof(buf)) == nullptr)
		return {};
	return std::string(buf);
}

std::vector<LocalIpv4Subnet> EnumerateLocalLanSubnets()
{
	std::vector<LocalIpv4Subnet> out;
	auto addUnique = [&](uint32_t ipHost, uint32_t maskHost, uint32_t bcastHost) {
		if(!IsUsableLanIpv4(ipHost))
			return;
		if(maskHost == 0u)
			maskHost = 0xFFFFFF00u;
		if(bcastHost == 0u)
			bcastHost = (ipHost & maskHost) | (~maskHost);
		for(const auto &e : out){
			if(e.ipHostOrder == ipHost)
				return;
		}
		out.push_back({ ipHost, maskHost, bcastHost });
	};

	// 1. Zero-permission UDP route-table probe: works on ALL Android API levels (Quest 3 / Pico 4)
	//    even where SELinux restricts getifaddrs(), and transmits zero network packets.
	if(EnsureSocketsReady()){
		static const char *const kRouteProbes[] = { "8.8.8.8", "1.1.1.1", "192.168.1.1", "10.0.0.1" };
		for(const char *probeIp : kRouteProbes){
			NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, 0);
			if(s == kBadSocket)
				continue;
			sockaddr_in dst{};
			dst.sin_family = AF_INET;
			dst.sin_port = htons(53);
			if(::inet_pton(AF_INET, probeIp, &dst.sin_addr) == 1 &&
			   ::connect(s, reinterpret_cast<const sockaddr *>(&dst), sizeof(dst)) == 0){
				sockaddr_in local{};
				socklen_t len = sizeof(local);
				if(::getsockname(s, reinterpret_cast<sockaddr *>(&local), &len) == 0 &&
				   local.sin_family == AF_INET){
					const uint32_t ipHost = ntohl(local.sin_addr.s_addr);
					addUnique(ipHost, 0xFFFFFF00u, (ipHost & 0xFFFFFF00u) | 0xFFu);
				}
			}
			CloseNativeSocket(static_cast<intptr_t>(s));
		}
	}

	// 2. Interface enumeration (picks up exact netmask/broadcast and multi-NIC PCs).
#ifdef _WIN32
	NativeSocket tmp = ::socket(AF_INET, SOCK_DGRAM, 0);
	if(tmp != kBadSocket){
		INTERFACE_INFO ifaces[32]{};
		DWORD bytesReturned = 0;
		if(::WSAIoctl(tmp, SIO_GET_INTERFACE_LIST, nullptr, 0,
		              ifaces, sizeof(ifaces), &bytesReturned, nullptr, nullptr) == 0){
			const size_t count = bytesReturned / sizeof(INTERFACE_INFO);
			for(size_t i = 0; i < count; ++i){
				const u_long fl = ifaces[i].iiFlags;
				if(!(fl & IFF_UP) || (fl & IFF_LOOPBACK))
					continue;
				const uint32_t ipHost = ntohl(ifaces[i].iiAddress.AddressIn.sin_addr.s_addr);
				const uint32_t maskHost = ntohl(ifaces[i].iiNetmask.AddressIn.sin_addr.s_addr);
				addUnique(ipHost, maskHost, (ipHost & maskHost) | (~maskHost));
			}
		}
		CloseNativeSocket(static_cast<intptr_t>(tmp));
	}
#else
	ifaddrs *ifaddr = nullptr;
	if(::getifaddrs(&ifaddr) == 0 && ifaddr != nullptr){
		for(ifaddrs *ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next){
			if(ifa->ifa_addr == nullptr || ifa->ifa_addr->sa_family != AF_INET)
				continue;
			if(!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK))
				continue;
			const uint32_t ipHost = ntohl(reinterpret_cast<const sockaddr_in *>(ifa->ifa_addr)->sin_addr.s_addr);
			uint32_t maskHost = 0xFFFFFF00u;
			if(ifa->ifa_netmask != nullptr && ifa->ifa_netmask->sa_family == AF_INET)
				maskHost = ntohl(reinterpret_cast<const sockaddr_in *>(ifa->ifa_netmask)->sin_addr.s_addr);
			uint32_t bcastHost = (ipHost & maskHost) | (~maskHost);
			if((ifa->ifa_flags & IFF_BROADCAST) && ifa->ifa_broadaddr != nullptr &&
			   ifa->ifa_broadaddr->sa_family == AF_INET){
				const uint32_t rawBcast = ntohl(reinterpret_cast<const sockaddr_in *>(ifa->ifa_broadaddr)->sin_addr.s_addr);
				if(rawBcast != 0u)
					bcastHost = rawBcast;
			}
			addUnique(ipHost, maskHost, bcastHost);
		}
		::freeifaddrs(ifaddr);
	}
#endif
	return out;
}

std::vector<std::string> EnumerateSubnetBroadcasts()
{
	std::vector<std::string> out;
	auto addUnique = [&](const std::string &ip) {
		if(ip.empty() || ip == "0.0.0.0")
			return;
		if(std::find(out.begin(), out.end(), ip) == out.end())
			out.push_back(ip);
	};
	for(const auto &sub : EnumerateLocalLanSubnets())
		addUnique(Ipv4HostToString(sub.bcastHostOrder));
	addUnique(kLanDiscoveryMulticastGroup);
	addUnique("255.255.255.255");
	return out;
}

void JoinLanMulticastGroup(NativeSocket s)
{
	in_addr groupAddr{};
	if(::inet_pton(AF_INET, kLanDiscoveryMulticastGroup, &groupAddr) != 1)
		return;
	const auto subs = EnumerateLocalLanSubnets();
	for(const auto &sub : subs){
		ip_mreq mreq{};
		mreq.imr_multiaddr = groupAddr;
		mreq.imr_interface.s_addr = htonl(sub.ipHostOrder);
		setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char *>(&mreq), sizeof(mreq));
	}
	{
		ip_mreq mreq{};
		mreq.imr_multiaddr = groupAddr;
		mreq.imr_interface.s_addr = htonl(INADDR_ANY);
		setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char *>(&mreq), sizeof(mreq));
	}
	if(!subs.empty()){
		in_addr outIf{};
		outIf.s_addr = htonl(subs.front().ipHostOrder);
		setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char *>(&outIf), sizeof(outIf));
	}
	int ttl = 2;
	setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char *>(&ttl), sizeof(ttl));
}

void AppendArpNeighborsForPrefix(uint32_t prefix24, uint32_t selfIpHost, std::vector<uint32_t> &out)
{
#ifndef _WIN32
	FILE *fp = std::fopen("/proc/net/arp", "r");
	if(fp == nullptr)
		return;
	char line[256]{};
	if(std::fgets(line, sizeof(line), fp) != nullptr){
		while(std::fgets(line, sizeof(line), fp) != nullptr){
			char ipStr[64]{};
			if(std::sscanf(line, "%63s", ipStr) != 1)
				continue;
			in_addr addr{};
			if(::inet_pton(AF_INET, ipStr, &addr) != 1)
				continue;
			const uint32_t ipHost = ntohl(addr.s_addr);
			if((ipHost & 0xFFFFFF00u) != prefix24 || ipHost == selfIpHost)
				continue;
			const uint8_t host = static_cast<uint8_t>(ipHost & 0xFFu);
			if(host == 0u || host == 255u)
				continue;
			if(std::find(out.begin(), out.end(), ipHost) == out.end())
				out.push_back(ipHost);
		}
	}
	std::fclose(fp);
#else
	(void)prefix24;
	(void)selfIpHost;
	(void)out;
#endif
}

} // namespace

std::string GetPrimaryLocalLanIpv4()
{
	const auto subs = EnumerateLocalLanSubnets();
	if(subs.empty())
		return {};
	return Ipv4HostToString(subs.front().ipHostOrder);
}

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
#ifdef SO_REUSEPORT
	setsockopt(s, SOL_SOCKET, SO_REUSEPORT, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
#endif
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
	JoinLanMulticastGroup(s);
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

bool LanDiscoveryResponder::BroadcastBeacon(const LanDiscoveryBeacon &currentBeacon, uint16_t beaconPort)
{
	if(!socketValid_)
		return false;
	ByteWriter reply(128);
	currentBeacon.Encode(reply);
	const auto subs = EnumerateLocalLanSubnets();
	if(!subs.empty()){
		in_addr outIf{};
		outIf.s_addr = htonl(subs.front().ipHostOrder);
		setsockopt(static_cast<NativeSocket>(sock_), IPPROTO_IP, IP_MULTICAST_IF,
		           reinterpret_cast<const char *>(&outIf), sizeof(outIf));
	}
	int ttl = 2;
	setsockopt(static_cast<NativeSocket>(sock_), IPPROTO_IP, IP_MULTICAST_TTL,
	           reinterpret_cast<const char *>(&ttl), sizeof(ttl));
	bool anySent = false;
	for(const std::string &target : EnumerateSubnetBroadcasts()){
		sockaddr_in dst{};
		dst.sin_family = AF_INET;
		dst.sin_port = htons(beaconPort);
		if(::inet_pton(AF_INET, target.c_str(), &dst.sin_addr) != 1)
			continue;
		const auto sent = ::sendto(
			static_cast<NativeSocket>(sock_),
			reinterpret_cast<const char *>(reply.Buffer().data()),
			static_cast<int>(reply.Size()),
			0,
			reinterpret_cast<const sockaddr *>(&dst),
			sizeof(dst));
		if(sent == static_cast<decltype(sent)>(reply.Size()))
			anySent = true;
	}
	return anySent;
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

	// Best-effort passive listener on UDP 23316 (kDefaultDiscoveryPort + 1) to catch
	// unsolicited subnet-directed host announcements from Quest 3 / Pico 4 / PCVR hosts.
	NativeSocket bs = ::socket(AF_INET, SOCK_DGRAM, 0);
	if(bs != kBadSocket){
		int reuse = 1;
		setsockopt(bs, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
#ifdef SO_REUSEPORT
		setsockopt(bs, SOL_SOCKET, SO_REUSEPORT, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
#endif
		int bbcast = 1;
		setsockopt(bs, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&bbcast), sizeof(bbcast));
		sockaddr_in baddr{};
		baddr.sin_family = AF_INET;
		baddr.sin_addr.s_addr = htonl(INADDR_ANY);
		baddr.sin_port = htons(static_cast<uint16_t>(kDefaultDiscoveryPort + 1));
		if(::bind(bs, reinterpret_cast<const sockaddr *>(&baddr), sizeof(baddr)) == 0 && SetNonBlocking(bs)){
			JoinLanMulticastGroup(bs);
			beaconSock_ = static_cast<intptr_t>(bs);
			beaconSocketValid_ = true;
		}else{
			CloseNativeSocket(static_cast<intptr_t>(bs));
		}
	}
	return true;
}

void LanDiscoveryScanner::Stop()
{
	if(socketValid_){
		CloseNativeSocket(sock_);
		sock_ = -1;
		socketValid_ = false;
	}
	if(beaconSocketValid_){
		CloseNativeSocket(beaconSock_);
		beaconSock_ = -1;
		beaconSocketValid_ = false;
	}
	sweepTargetsHostOrder_.clear();
	sweepCursor_ = 0;
	sweepPassesRemaining_ = 0;
	lastSweepBatchMs_ = 0;
	nextSweepPassAtMs_ = 0;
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

bool LanDiscoveryScanner::SendBroadcastQueries(uint16_t targetPort, bool restartUnicastSweep)
{
	if(!socketValid_)
		return false;
	const auto subnets = EnumerateLocalLanSubnets();
	if(!subnets.empty()){
		in_addr outIf{};
		outIf.s_addr = htonl(subnets.front().ipHostOrder);
		setsockopt(static_cast<NativeSocket>(sock_), IPPROTO_IP, IP_MULTICAST_IF,
		           reinterpret_cast<const char *>(&outIf), sizeof(outIf));
	}
	int ttl = 2;
	setsockopt(static_cast<NativeSocket>(sock_), IPPROTO_IP, IP_MULTICAST_TTL,
	           reinterpret_cast<const char *>(&ttl), sizeof(ttl));

	bool anySent = false;
	for(const std::string &target : EnumerateSubnetBroadcasts()){
		if(SendQuery(targetPort, target))
			anySent = true;
	}
	if(SendQuery(targetPort, "127.0.0.1"))
		anySent = true;

	// Queue an ARP-safe, time-paced two-pass /24 unicast sweep (8 targets per 20 ms)
	// so Wi-Fi headsets (Quest 3 <-> Pico 4) reliably discover each other without
	// overflowing Linux's 128-entry ARP cache or dropping packets on sleeping Wi-Fi radios.
	// Pass 1 wakes sleeping peers & resolves ARP; Pass 2 reaches every resolved peer cleanly.
	if(restartUnicastSweep || !IsSweepActive()){
		sweepPort_ = targetPort;
		sweepTargetsHostOrder_.clear();
		sweepCursor_ = 0;
		sweepPassesRemaining_ = 2;
		lastSweepBatchMs_ = 0;
		nextSweepPassAtMs_ = 0;
		std::vector<uint32_t> seenPrefixes;
		for(const auto &sub : subnets){
			const uint32_t prefix24 = sub.ipHostOrder & 0xFFFFFF00u;
			if(std::find(seenPrefixes.begin(), seenPrefixes.end(), prefix24) != seenPrefixes.end())
				continue;
			seenPrefixes.push_back(prefix24);
			// Probe already-cached ARP neighbors first for instant discovery.
			AppendArpNeighborsForPrefix(prefix24, sub.ipHostOrder, sweepTargetsHostOrder_);
			for(uint32_t host = 1u; host <= 254u; ++host){
				const uint32_t candidate = prefix24 | host;
				if(candidate == sub.ipHostOrder)
					continue;
				if(std::find(sweepTargetsHostOrder_.begin(), sweepTargetsHostOrder_.end(), candidate) ==
				   sweepTargetsHostOrder_.end()){
					sweepTargetsHostOrder_.push_back(candidate);
				}
			}
			if(seenPrefixes.size() >= 2u)
				break;
		}
		if(sweepTargetsHostOrder_.empty())
			sweepPassesRemaining_ = 0;
		else
			PumpUnicastSweep(0u);
	}
	return anySent || !sweepTargetsHostOrder_.empty();
}

void LanDiscoveryScanner::PumpUnicastSweep(uint32_t nowMs)
{
	if(!socketValid_ || sweepTargetsHostOrder_.empty())
		return;
	if(sweepCursor_ >= sweepTargetsHostOrder_.size()){
		if(sweepPassesRemaining_ <= 1){
			sweepPassesRemaining_ = 0;
			return;
		}
		if(nowMs != 0u && nextSweepPassAtMs_ != 0u && nowMs < nextSweepPassAtMs_)
			return;
		--sweepPassesRemaining_;
		sweepCursor_ = 0;
		nextSweepPassAtMs_ = 0;
	}
	// Pace to 8 unicast targets every 20 ms (~0.64 s per /24 pass) so we never burst
	// 254 ARP probes at once and trip kernel gc_thresh1 or Wi-Fi AP rate limits.
	if(nowMs != 0u && lastSweepBatchMs_ != 0u && (nowMs - lastSweepBatchMs_) < 20u)
		return;
	lastSweepBatchMs_ = nowMs;

	ByteWriter q(16);
	q.WriteU32(kProtocolMagic);
	q.WriteU8(static_cast<uint8_t>(PacketType::DiscoveryQuery));
	q.WriteU16(kProtocolVersion);

	constexpr size_t kPerBatch = 8u;
	const size_t end = std::min(sweepTargetsHostOrder_.size(), sweepCursor_ + kPerBatch);
	sockaddr_in dst{};
	dst.sin_family = AF_INET;
	dst.sin_port = htons(sweepPort_);
	for(; sweepCursor_ < end; ++sweepCursor_){
		dst.sin_addr.s_addr = htonl(sweepTargetsHostOrder_[sweepCursor_]);
		::sendto(
			static_cast<NativeSocket>(sock_),
			reinterpret_cast<const char *>(q.Buffer().data()),
			static_cast<int>(q.Size()),
			0,
			reinterpret_cast<const sockaddr *>(&dst),
			sizeof(dst));
	}
	if(sweepCursor_ >= sweepTargetsHostOrder_.size()){
		if(sweepPassesRemaining_ > 1)
			nextSweepPassAtMs_ = nowMs + 250u;
		else
			sweepPassesRemaining_ = 0;
	}
}

void LanDiscoveryScanner::PollSocket(intptr_t s, uint32_t nowMs)
{
	uint8_t buf[512]{};
	for(int i = 0; i < 32; ++i){
		sockaddr_in from{};
		socklen_t fromLen = sizeof(from);
		const auto n = ::recvfrom(
			static_cast<NativeSocket>(s),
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
			if((entry.hostIp == ipStr && entry.beacon.gamePort == beacon.gamePort) ||
			   (!beacon.roomCode.empty() && entry.beacon.roomCode == beacon.roomCode &&
			    entry.beacon.gamePort == beacon.gamePort)){
				// Prefer non-loopback LAN IP if we hear the same room on both loopback and LAN.
				if(entry.hostIp == "127.0.0.1" && ipStr != "127.0.0.1")
					entry.hostIp = ipStr;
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
}

void LanDiscoveryScanner::Poll(uint32_t nowMs, uint32_t ttlMs)
{
	if(!socketValid_)
		return;

	PumpUnicastSweep(nowMs);
	PollSocket(sock_, nowMs);
	if(beaconSocketValid_)
		PollSocket(beaconSock_, nowMs);

	servers_.erase(
		std::remove_if(servers_.begin(), servers_.end(), [&](const DiscoveredLanServer &s) {
			return nowMs >= s.lastSeenMs && (nowMs - s.lastSeenMs) > ttlMs;
		}),
		servers_.end());
}

} // namespace lcvr::net
