#pragma once
#ifndef LIBERTYVR_NET_SERVER_FAVORITES_H
#define LIBERTYVR_NET_SERVER_FAVORITES_H

#include "NetManifest.h"
#include "NetProtocol.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace lcvr::net {

struct SavedFavoriteServer {
	std::string name;
	std::string hostIp = "127.0.0.1";
	uint16_t port = kDefaultGamePort;
	std::string brokerIp;
	uint16_t brokerPort = kDefaultBrokerPort;
	std::string roomCode;
	std::string password;
	uint64_t serverKeyFingerprint = 0u; // Optional TOFU pinned 64-bit server public-key fingerprint
};

namespace detail {
inline std::string CleanFavField(const std::string &s, size_t maxLen = 63u)
{
	std::string out;
	out.reserve(std::min(s.size(), maxLen));
	for(char c : s){
		if(out.size() >= maxLen) break;
		if(c == '\r' || c == '\n' || c == '|') continue;
		out.push_back(c);
	}
	return out;
}
} // namespace detail

inline std::string SerializeFavoriteServers(const std::vector<SavedFavoriteServer> &list)
{
	std::ostringstream os;
	os << "# Liberty City VR Saved Multiplayer Favorites\n";
	for(const auto &f : list){
		os << detail::CleanFavField(f.name, 48u) << "|"
		   << detail::CleanFavField(f.hostIp, 63u) << "|"
		   << static_cast<unsigned>(f.port) << "|"
		   << detail::CleanFavField(f.brokerIp, 63u) << "|"
		   << static_cast<unsigned>(f.brokerPort) << "|"
		   << detail::CleanFavField(f.roomCode, 16u) << "|"
		   << detail::CleanFavField(f.password, 32u);
		if(f.serverKeyFingerprint != 0u)
			os << "|" << FormatKeyFingerprintHex(f.serverKeyFingerprint);
		os << "\n";
	}
	return os.str();
}

inline std::vector<SavedFavoriteServer> ParseFavoriteServers(const std::string &text)
{
	std::vector<SavedFavoriteServer> out;
	std::istringstream is(text);
	std::string line;
	while(std::getline(is, line)){
		while(!line.empty() && (line.back() == '\r' || line.back() == '\n'))
			line.pop_back();
		if(line.empty() || line[0] == '#')
			continue;
		std::vector<std::string> cols;
		size_t start = 0;
		while(true){
			const size_t sep = line.find('|', start);
			if(sep == std::string::npos){
				cols.push_back(line.substr(start));
				break;
			}
			cols.push_back(line.substr(start, sep - start));
			start = sep + 1;
		}
		if(cols.size() < 3u)
			continue;
		SavedFavoriteServer f{};
		f.name = detail::CleanFavField(cols[0], 48u);
		f.hostIp = detail::CleanFavField(cols[1], 63u);
		f.port = static_cast<uint16_t>(std::clamp<long>(std::strtol(cols[2].c_str(), nullptr, 10), 1, 65535));
		if(cols.size() >= 4u) f.brokerIp = detail::CleanFavField(cols[3], 63u);
		if(cols.size() >= 5u && !cols[4].empty())
			f.brokerPort = static_cast<uint16_t>(std::clamp<long>(std::strtol(cols[4].c_str(), nullptr, 10), 1, 65535));
		if(cols.size() >= 6u) f.roomCode = detail::CleanFavField(cols[5], 16u);
		if(cols.size() >= 7u) f.password = detail::CleanFavField(cols[6], 32u);
		if(cols.size() >= 8u && !cols[7].empty())
			f.serverKeyFingerprint = ParseKeyFingerprintHex(cols[7]);
		if(f.name.empty())
			f.name = f.hostIp + ":" + std::to_string(f.port);
		if(!f.hostIp.empty() || !f.roomCode.empty()){
			out.push_back(std::move(f));
			if(out.size() >= 24u)
				break;
		}
	}
	return out;
}

inline bool LoadFavoriteServersFromFile(const std::string &path, std::vector<SavedFavoriteServer> &out)
{
	if(path.empty()) return false;
	std::ifstream ifs(path);
	if(!ifs) return false;
	std::ostringstream ss;
	ss << ifs.rdbuf();
	out = ParseFavoriteServers(ss.str());
	return true;
}

inline bool SaveFavoriteServersToFile(const std::string &path, const std::vector<SavedFavoriteServer> &list)
{
	if(path.empty()) return false;
	std::ofstream ofs(path, std::ios::trunc);
	if(!ofs) return false;
	ofs << SerializeFavoriteServers(list);
	return ofs.good();
}

inline void UpsertFavoriteServer(std::vector<SavedFavoriteServer> &list, const SavedFavoriteServer &entry)
{
	for(auto &f : list){
		const bool sameEndpoint = (!entry.hostIp.empty() && f.hostIp == entry.hostIp && f.port == entry.port);
		const bool sameCode = (!entry.roomCode.empty() && f.roomCode == entry.roomCode && f.brokerIp == entry.brokerIp);
		if(sameEndpoint || sameCode){
			f = entry;
			return;
		}
	}
	if(list.size() >= 24u)
		list.erase(list.begin());
	list.push_back(entry);
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_SERVER_FAVORITES_H
