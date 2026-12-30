#pragma once
#ifndef LIBERTYVR_NET_STUDIO_CONFIG_H
#define LIBERTYVR_NET_STUDIO_CONFIG_H

#include "NetProtocol.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace lcvr {
namespace net {

struct NetStudioSavedConfig {
	std::string serverName = "LCVR Dedicated Server";
	uint16_t port = kDefaultGamePort;
	uint8_t maxPlayers = 16;
	int modeIdx = 0;           // 0=FreeRoamCoop..10=StoryCoop (FreeRoamNoTraffic retired)
	int arenaIdx = 0;          // 0=LibertyCity..12=CochraneDam
	int engineVariantIdx = 0;  // 0=Classic, 1=Upstate
	int weaponVariantIdx = 0;  // 0=StockGta3, 1=TriPack3
	int coopDifficultyIdx = 1; // 0=Classic, 1=CoopBalanced, 2=Hard, 3=LibertyNightmare
	int coopSharedLives = 2;   // 0..10 (0 = solo bleedout fails immediately)
	int trafficIdx = 2;        // Normal
	int wantedIdx = 1;         // PerPlayer
	int maxWantedStars = 6;
	int matchKillLimit = 20;
	int matchTimeLimitMin = 5;
	int matchTargetRounds = 6;
	int objectiveTargetValue = 0; // 0 = mode smart default
	int raceVehicleClassIdx = 0;  // 0=Sports(Banshee)..5=Chaos(Rhino)
	int minPlayersToStart = 1;
	bool requireStrictEvenTeams = false;
	bool stealthRuleset = false;
	bool friendlyFire = false;
	bool highStarEvasionDecay = false;
	bool allowCheats = false;
	bool unlockAllIslands = true;
	int voiceIdx = 0;          // Off
	std::string brokerIp;
	uint16_t brokerPort = kDefaultBrokerPort;
	std::string lobbyPassword;
	bool inviteOnly = false;
	uint32_t idleTimeoutSec = 0; // 0 = disabled
	uint16_t maxPacketsPerSec = 240;
	std::string adminLogFile;

	bool showWorld = false;
	bool dualPov = false;
	bool showSyncLabels = true;
	bool showRadar = true;
	float hmdFovDeg = 96.0f;
	float timeOfDayHour = 12.0f;
	bool advanceClock = true;
	int weather = 0;           // 0=Sunny..3=Foggy
	bool autoCloseLaunchedFlatClients = true;
};

namespace detail {
inline std::string TrimStudioConfigStr(const std::string &s)
{
	size_t b = 0;
	while(b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
	size_t e = s.size();
	while(e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
	return s.substr(b, e - b);
}

inline std::string SanitizeStudioIniValue(const std::string &s, size_t maxLen = 63u)
{
	std::string out;
	out.reserve(std::min(s.size(), maxLen));
	for(char c : s){
		if(out.size() >= maxLen) break;
		if(c == '\r' || c == '\n') continue;
		out.push_back(c);
	}
	return out;
}

inline bool ParseStudioBool(const std::string &v, bool fallback)
{
	if(v == "1" || v == "true" || v == "TRUE" || v == "yes") return true;
	if(v == "0" || v == "false" || v == "FALSE" || v == "no") return false;
	return fallback;
}
} // namespace detail

inline std::string SerializeNetStudioConfig(const NetStudioSavedConfig &cfg)
{
	std::ostringstream os;
	os << "[NetStudio]\n";
	os << "ServerName=" << detail::SanitizeStudioIniValue(cfg.serverName, 63u) << "\n";
	os << "Port=" << static_cast<unsigned>(cfg.port) << "\n";
	os << "MaxPlayers=" << static_cast<unsigned>(std::clamp<int>(cfg.maxPlayers, 2, 32)) << "\n";
	os << "ModeIdx=" << std::clamp(cfg.modeIdx, 0, 12) << "\n";
	os << "ArenaIdx=" << std::clamp(cfg.arenaIdx, 0, 15) << "\n";
	os << "EngineVariantIdx=" << std::clamp(cfg.engineVariantIdx, 0, 1) << "\n";
	os << "WeaponVariantIdx=" << std::clamp(cfg.weaponVariantIdx, 0, 1) << "\n";
	os << "CoopDifficultyIdx=" << std::clamp(cfg.coopDifficultyIdx, 0, 3) << "\n";
	os << "CoopSharedLives=" << std::clamp(cfg.coopSharedLives, 0, 10) << "\n";
	os << "TrafficIdx=" << std::clamp(cfg.trafficIdx, 0, 2) << "\n";
	os << "WantedIdx=" << std::clamp(cfg.wantedIdx, 0, 2) << "\n";
	os << "MaxWantedStars=" << std::clamp(cfg.maxWantedStars, 1, 6) << "\n";
	os << "MatchKillLimit=" << std::clamp(cfg.matchKillLimit, 5, 100) << "\n";
	os << "MatchTimeLimitMin=" << std::clamp(cfg.matchTimeLimitMin, 1, 30) << "\n";
	os << "MatchTargetRounds=" << std::clamp(cfg.matchTargetRounds, 1, 20) << "\n";
	os << "ObjectiveTargetValue=" << std::clamp(cfg.objectiveTargetValue, 0, 20000) << "\n";
	os << "RaceVehicleClass=" << std::clamp(cfg.raceVehicleClassIdx, 0, 5) << "\n";
	os << "MinPlayersToStart=" << std::clamp(cfg.minPlayersToStart, 1, 16) << "\n";
	os << "RequireStrictEvenTeams=" << (cfg.requireStrictEvenTeams ? 1 : 0) << "\n";
	os << "StealthRuleset=" << (cfg.stealthRuleset ? 1 : 0) << "\n";
	os << "FriendlyFire=" << (cfg.friendlyFire ? 1 : 0) << "\n";
	os << "HighStarEvasionDecay=" << (cfg.highStarEvasionDecay ? 1 : 0) << "\n";
	os << "AllowCheats=" << (cfg.allowCheats ? 1 : 0) << "\n";
	os << "UnlockAllIslands=" << (cfg.unlockAllIslands ? 1 : 0) << "\n";
	os << "VoiceIdx=" << std::clamp(cfg.voiceIdx, 0, 2) << "\n";
	os << "BrokerIp=" << detail::SanitizeStudioIniValue(cfg.brokerIp, 63u) << "\n";
	os << "BrokerPort=" << static_cast<unsigned>(std::clamp<int>(cfg.brokerPort, 1, 65535)) << "\n";
	os << "LobbyPassword=" << detail::SanitizeStudioIniValue(cfg.lobbyPassword, 32u) << "\n";
	os << "InviteOnly=" << (cfg.inviteOnly ? 1 : 0) << "\n";
	os << "IdleTimeoutSec=" << static_cast<unsigned>(std::clamp<uint32_t>(cfg.idleTimeoutSec, 0u, 7200u)) << "\n";
	os << "MaxPacketsPerSec=" << static_cast<unsigned>(std::clamp<int>(cfg.maxPacketsPerSec, 60, 2000)) << "\n";
	os << "AdminLogFile=" << detail::SanitizeStudioIniValue(cfg.adminLogFile, 127u) << "\n";
	os << "ShowWorld=" << (cfg.showWorld ? 1 : 0) << "\n";
	os << "DualPov=" << (cfg.dualPov ? 1 : 0) << "\n";
	os << "ShowSyncLabels=" << (cfg.showSyncLabels ? 1 : 0) << "\n";
	os << "ShowRadar=" << (cfg.showRadar ? 1 : 0) << "\n";
	char fbuf[32];
	std::snprintf(fbuf, sizeof(fbuf), "%.2f", std::clamp(cfg.hmdFovDeg, 70.0f, 115.0f));
	os << "HmdFovDeg=" << fbuf << "\n";
	std::snprintf(fbuf, sizeof(fbuf), "%.2f", std::clamp(cfg.timeOfDayHour, 0.0f, 23.95f));
	os << "TimeOfDayHour=" << fbuf << "\n";
	os << "AdvanceClock=" << (cfg.advanceClock ? 1 : 0) << "\n";
	os << "Weather=" << std::clamp(cfg.weather, 0, 3) << "\n";
	os << "AutoCloseLaunchedFlatClients=" << (cfg.autoCloseLaunchedFlatClients ? 1 : 0) << "\n";
	return os.str();
}

inline bool ParseNetStudioConfig(const std::string &text, NetStudioSavedConfig &out)
{
	std::istringstream is(text);
	std::string line;
	bool anyKey = false;
	while(std::getline(is, line)){
		const std::string trimmed = detail::TrimStudioConfigStr(line);
		if(trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';' || trimmed[0] == '[')
			continue;
		const size_t eq = trimmed.find('=');
		if(eq == std::string::npos)
			continue;
		const std::string key = detail::TrimStudioConfigStr(trimmed.substr(0, eq));
		const std::string val = detail::TrimStudioConfigStr(trimmed.substr(eq + 1));
		if(key.empty())
			continue;

		if(key == "ServerName"){
			const std::string clean = detail::SanitizeStudioIniValue(val, 63u);
			if(!clean.empty()) out.serverName = clean;
			anyKey = true;
		}else if(key == "Port"){
			out.port = static_cast<uint16_t>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 65535));
			anyKey = true;
		}else if(key == "MaxPlayers"){
			out.maxPlayers = static_cast<uint8_t>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 2, 32));
			anyKey = true;
		}else if(key == "ModeIdx"){
			out.modeIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 12));
			anyKey = true;
		}else if(key == "ArenaIdx"){
			out.arenaIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 15));
			anyKey = true;
		}else if(key == "EngineVariantIdx"){
			out.engineVariantIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 1));
			anyKey = true;
		}else if(key == "WeaponVariantIdx"){
			out.weaponVariantIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 1));
			anyKey = true;
		}else if(key == "CoopDifficultyIdx"){
			out.coopDifficultyIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 3));
			anyKey = true;
		}else if(key == "CoopSharedLives"){
			out.coopSharedLives = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 10));
			anyKey = true;
		}else if(key == "TrafficIdx"){
			out.trafficIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 2));
			anyKey = true;
		}else if(key == "WantedIdx"){
			out.wantedIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 2));
			anyKey = true;
		}else if(key == "MaxWantedStars"){
			out.maxWantedStars = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 1, 6));
			anyKey = true;
		}else if(key == "MatchKillLimit"){
			out.matchKillLimit = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 5, 100));
			anyKey = true;
		}else if(key == "MatchTimeLimitMin"){
			out.matchTimeLimitMin = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 1, 30));
			anyKey = true;
		}else if(key == "MatchTargetRounds"){
			out.matchTargetRounds = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 1, 20));
			anyKey = true;
		}else if(key == "ObjectiveTargetValue"){
			out.objectiveTargetValue = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 20000));
			anyKey = true;
		}else if(key == "RaceVehicleClass"){
			out.raceVehicleClassIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 5));
			anyKey = true;
		}else if(key == "MinPlayersToStart"){
			out.minPlayersToStart = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 1, 16));
			anyKey = true;
		}else if(key == "RequireStrictEvenTeams"){
			out.requireStrictEvenTeams = detail::ParseStudioBool(val, out.requireStrictEvenTeams);
			anyKey = true;
		}else if(key == "StealthRuleset"){
			out.stealthRuleset = detail::ParseStudioBool(val, out.stealthRuleset);
			anyKey = true;
		}else if(key == "FriendlyFire"){
			out.friendlyFire = detail::ParseStudioBool(val, out.friendlyFire);
			anyKey = true;
		}else if(key == "HighStarEvasionDecay"){
			out.highStarEvasionDecay = detail::ParseStudioBool(val, out.highStarEvasionDecay);
			anyKey = true;
		}else if(key == "AllowCheats"){
			out.allowCheats = detail::ParseStudioBool(val, out.allowCheats);
			anyKey = true;
		}else if(key == "UnlockAllIslands"){
			out.unlockAllIslands = detail::ParseStudioBool(val, out.unlockAllIslands);
			anyKey = true;
		}else if(key == "VoiceIdx"){
			out.voiceIdx = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 2));
			anyKey = true;
		}else if(key == "BrokerIp"){
			out.brokerIp = detail::SanitizeStudioIniValue(val, 63u);
			anyKey = true;
		}else if(key == "BrokerPort"){
			out.brokerPort = static_cast<uint16_t>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 1, 65535));
			anyKey = true;
		}else if(key == "LobbyPassword"){
			out.lobbyPassword = detail::SanitizeStudioIniValue(val, 32u);
			anyKey = true;
		}else if(key == "InviteOnly"){
			out.inviteOnly = detail::ParseStudioBool(val, out.inviteOnly);
			anyKey = true;
		}else if(key == "IdleTimeoutSec"){
			out.idleTimeoutSec = static_cast<uint32_t>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 7200));
			anyKey = true;
		}else if(key == "MaxPacketsPerSec"){
			out.maxPacketsPerSec = static_cast<uint16_t>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 60, 2000));
			anyKey = true;
		}else if(key == "AdminLogFile"){
			out.adminLogFile = detail::SanitizeStudioIniValue(val, 127u);
			anyKey = true;
		}else if(key == "ShowWorld"){
			out.showWorld = detail::ParseStudioBool(val, out.showWorld);
			anyKey = true;
		}else if(key == "DualPov"){
			out.dualPov = detail::ParseStudioBool(val, out.dualPov);
			anyKey = true;
		}else if(key == "ShowSyncLabels"){
			out.showSyncLabels = detail::ParseStudioBool(val, out.showSyncLabels);
			anyKey = true;
		}else if(key == "ShowRadar"){
			out.showRadar = detail::ParseStudioBool(val, out.showRadar);
			anyKey = true;
		}else if(key == "HmdFovDeg"){
			const float f = std::strtof(val.c_str(), nullptr);
			if(std::isfinite(f)) out.hmdFovDeg = std::clamp(f, 70.0f, 115.0f);
			anyKey = true;
		}else if(key == "TimeOfDayHour"){
			const float f = std::strtof(val.c_str(), nullptr);
			if(std::isfinite(f)) out.timeOfDayHour = std::clamp(f, 0.0f, 23.95f);
			anyKey = true;
		}else if(key == "AdvanceClock"){
			out.advanceClock = detail::ParseStudioBool(val, out.advanceClock);
			anyKey = true;
		}else if(key == "Weather"){
			out.weather = static_cast<int>(std::clamp<long>(std::strtol(val.c_str(), nullptr, 10), 0, 3));
			anyKey = true;
		}else if(key == "AutoCloseLaunchedFlatClients"){
			out.autoCloseLaunchedFlatClients = detail::ParseStudioBool(val, out.autoCloseLaunchedFlatClients);
			anyKey = true;
		}
	}
	return anyKey;
}

inline bool SaveNetStudioConfigFile(const std::string &path, const NetStudioSavedConfig &cfg)
{
	std::ofstream ofs(path, std::ios::out | std::ios::trunc);
	if(!ofs.is_open())
		return false;
	ofs << SerializeNetStudioConfig(cfg);
	ofs.flush();
	return ofs.good();
}

inline bool LoadNetStudioConfigFile(const std::string &path, NetStudioSavedConfig &out)
{
	std::ifstream ifs(path, std::ios::in);
	if(!ifs.is_open())
		return false;
	std::ostringstream ss;
	ss << ifs.rdbuf();
	return ParseNetStudioConfig(ss.str(), out);
}

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_STUDIO_CONFIG_H
