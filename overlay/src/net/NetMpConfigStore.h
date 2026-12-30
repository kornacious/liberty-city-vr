#pragma once
#ifndef LIBERTYVR_NET_MP_CONFIG_STORE_H
#define LIBERTYVR_NET_MP_CONFIG_STORE_H

#include "NetCoopDifficulty.h"
#include "NetManifest.h"
#include "NetProtocol.h"
#include "NetVoiceChat.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace lcvr::net {

struct SavedMultiplayerConfig {
	GameModeId mode = GameModeId::FreeRoamCoop;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	uint8_t maxPlayers = 4;
	CoopDifficultyPreset coopDifficulty = CoopDifficultyPreset::CoopBalanced;
	uint8_t coopSharedLives = 3;
	std::string coopSavePath; // Empty = New Co-op Campaign
	TrafficDensityMode traffic = TrafficDensityMode::Normal;
	WantedPolicy wanted = WantedPolicy::PerPlayer;
	uint8_t maxWantedStars = 6;
	bool cheatsAllowed = false;
	bool unlockAllIslands = true;
	bool friendlyFire = false;
	bool stealthRuleset = false;
	uint8_t minPlayers = 1;
	uint8_t targetRounds = 6;
	uint16_t killLimit = 20;
	uint16_t timeLimitMin = 5;
	uint16_t objectiveTarget = 0;
	RaceVehicleClass raceVehicleClass = RaceVehicleClass::Sports;
	bool strictEvenTeams = false;
	bool inviteOnly = false;
	std::string lobbyPassword;
	VoiceChannelMode voiceMode = VoiceChannelMode::Off;
	VoiceInputMode voiceInputMode = VoiceInputMode::OpenMicVad;
	uint8_t masterVoiceVolumePct = 100;
	bool showPlayerNameplates = true;
	std::string directHostIp = "127.0.0.1";
	uint16_t directPort = kDefaultGamePort;
	std::string playerName; // Empty = HostVR / ClientVR default
	std::string brokerIp;
	uint16_t brokerPort = kDefaultBrokerPort;
};

namespace detail {
inline std::string CleanCfgLineValue(const std::string &s, size_t maxLen = 256u)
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
} // namespace detail

inline std::string SerializeMultiplayerConfig(const SavedMultiplayerConfig &cfg)
{
	std::ostringstream os;
	os << "# Liberty City VR Multiplayer Configuration (auto-saved)\n";
	os << "version=1\n";
	os << "mode=" << static_cast<unsigned>(cfg.mode) << "\n";
	os << "arena=" << static_cast<unsigned>(cfg.arena) << "\n";
	os << "max_players=" << static_cast<unsigned>(cfg.maxPlayers) << "\n";
	os << "coop_difficulty=" << static_cast<unsigned>(cfg.coopDifficulty) << "\n";
	os << "coop_shared_lives=" << static_cast<unsigned>(cfg.coopSharedLives) << "\n";
	os << "coop_save_path=" << detail::CleanCfgLineValue(cfg.coopSavePath, 512u) << "\n";
	os << "traffic=" << static_cast<unsigned>(cfg.traffic) << "\n";
	os << "wanted=" << static_cast<unsigned>(cfg.wanted) << "\n";
	os << "max_wanted_stars=" << static_cast<unsigned>(cfg.maxWantedStars) << "\n";
	os << "cheats_allowed=" << (cfg.cheatsAllowed ? 1u : 0u) << "\n";
	os << "unlock_all_islands=" << (cfg.unlockAllIslands ? 1u : 0u) << "\n";
	os << "friendly_fire=" << (cfg.friendlyFire ? 1u : 0u) << "\n";
	os << "stealth_ruleset=" << (cfg.stealthRuleset ? 1u : 0u) << "\n";
	os << "min_players=" << static_cast<unsigned>(cfg.minPlayers) << "\n";
	os << "target_rounds=" << static_cast<unsigned>(cfg.targetRounds) << "\n";
	os << "kill_limit=" << static_cast<unsigned>(cfg.killLimit) << "\n";
	os << "time_limit_min=" << static_cast<unsigned>(cfg.timeLimitMin) << "\n";
	os << "objective_target=" << static_cast<unsigned>(cfg.objectiveTarget) << "\n";
	os << "race_vehicle_class=" << static_cast<unsigned>(cfg.raceVehicleClass) << "\n";
	os << "strict_even_teams=" << (cfg.strictEvenTeams ? 1u : 0u) << "\n";
	os << "invite_only=" << (cfg.inviteOnly ? 1u : 0u) << "\n";
	os << "lobby_password=" << detail::CleanCfgLineValue(cfg.lobbyPassword, 32u) << "\n";
	os << "voice_mode=" << static_cast<unsigned>(cfg.voiceMode) << "\n";
	os << "voice_input_mode=" << static_cast<unsigned>(cfg.voiceInputMode) << "\n";
	os << "master_voice_vol=" << static_cast<unsigned>(cfg.masterVoiceVolumePct) << "\n";
	os << "show_nameplates=" << (cfg.showPlayerNameplates ? 1u : 0u) << "\n";
	os << "direct_host_ip=" << detail::CleanCfgLineValue(cfg.directHostIp, 63u) << "\n";
	os << "direct_port=" << static_cast<unsigned>(cfg.directPort) << "\n";
	os << "player_name=" << detail::CleanCfgLineValue(cfg.playerName, 23u) << "\n";
	os << "broker_ip=" << detail::CleanCfgLineValue(cfg.brokerIp, 63u) << "\n";
	os << "broker_port=" << static_cast<unsigned>(cfg.brokerPort) << "\n";
	return os.str();
}

inline SavedMultiplayerConfig ParseMultiplayerConfig(const std::string &text)
{
	SavedMultiplayerConfig cfg{};
	std::istringstream is(text);
	std::string line;
	while(std::getline(is, line)){
		while(!line.empty() && (line.back() == '\r' || line.back() == '\n'))
			line.pop_back();
		if(line.empty() || line[0] == '#')
			continue;
		const size_t eq = line.find('=');
		if(eq == std::string::npos)
			continue;
		const std::string k = line.substr(0, eq);
		const std::string v = line.substr(eq + 1);
		auto asLong = [&](long defVal) -> long {
			if(v.empty()) return defVal;
			return std::strtol(v.c_str(), nullptr, 10);
		};
		if(k == "mode"){
			const long raw = asLong(static_cast<long>(GameModeId::FreeRoamCoop));
			if(raw >= 0 && raw <= static_cast<long>(GameModeId::StoryCoop))
				cfg.mode = static_cast<GameModeId>(raw);
		}else if(k == "arena"){
			const long raw = asLong(0);
			if(raw >= 0 && raw <= static_cast<long>(kMaxArenaMapId))
				cfg.arena = static_cast<ArenaMapId>(raw);
		}else if(k == "max_players"){
			cfg.maxPlayers = static_cast<uint8_t>(std::clamp<long>(asLong(4), 2, 32));
		}else if(k == "coop_difficulty"){
			cfg.coopDifficulty = ClampCoopDifficultyPreset(static_cast<uint8_t>(std::clamp<long>(asLong(1), 0, 3)));
		}else if(k == "coop_shared_lives"){
			cfg.coopSharedLives = static_cast<uint8_t>(std::clamp<long>(asLong(3), 0, 10));
		}else if(k == "coop_save_path"){
			cfg.coopSavePath = detail::CleanCfgLineValue(v, 512u);
		}else if(k == "traffic"){
			const long raw = asLong(static_cast<long>(TrafficDensityMode::Normal));
			if(raw >= 0 && raw <= static_cast<long>(TrafficDensityMode::Normal))
				cfg.traffic = static_cast<TrafficDensityMode>(raw);
		}else if(k == "wanted"){
			const long raw = asLong(static_cast<long>(WantedPolicy::PerPlayer));
			if(raw >= 0 && raw <= static_cast<long>(WantedPolicy::SharedCoop))
				cfg.wanted = static_cast<WantedPolicy>(raw);
		}else if(k == "max_wanted_stars"){
			cfg.maxWantedStars = static_cast<uint8_t>(std::clamp<long>(asLong(6), 1, 6));
		}else if(k == "cheats_allowed"){
			cfg.cheatsAllowed = (asLong(0) != 0);
		}else if(k == "unlock_all_islands"){
			cfg.unlockAllIslands = (asLong(1) != 0);
		}else if(k == "friendly_fire"){
			cfg.friendlyFire = (asLong(0) != 0);
		}else if(k == "stealth_ruleset"){
			cfg.stealthRuleset = (asLong(0) != 0);
		}else if(k == "min_players"){
			cfg.minPlayers = static_cast<uint8_t>(std::clamp<long>(asLong(1), 1, 32));
		}else if(k == "target_rounds"){
			cfg.targetRounds = static_cast<uint8_t>(std::clamp<long>(asLong(6), 1, 20));
		}else if(k == "kill_limit"){
			cfg.killLimit = static_cast<uint16_t>(std::clamp<long>(asLong(20), 5, 100));
		}else if(k == "time_limit_min"){
			cfg.timeLimitMin = static_cast<uint16_t>(std::clamp<long>(asLong(5), 1, 30));
		}else if(k == "objective_target"){
			cfg.objectiveTarget = static_cast<uint16_t>(std::clamp<long>(asLong(0), 0, 65535));
		}else if(k == "race_vehicle_class"){
			cfg.raceVehicleClass = static_cast<RaceVehicleClass>(
				std::clamp<long>(asLong(0), 0, static_cast<long>(kRaceVehicleClassCount) - 1));
		}else if(k == "strict_even_teams"){
			cfg.strictEvenTeams = (asLong(0) != 0);
		}else if(k == "invite_only"){
			cfg.inviteOnly = (asLong(0) != 0);
		}else if(k == "lobby_password"){
			cfg.lobbyPassword = detail::CleanCfgLineValue(v, 32u);
		}else if(k == "voice_mode"){
			const long raw = asLong(static_cast<long>(VoiceChannelMode::Off));
			if(raw >= 0 && raw <= 2)
				cfg.voiceMode = static_cast<VoiceChannelMode>(raw);
		}else if(k == "voice_input_mode"){
			const long raw = asLong(static_cast<long>(VoiceInputMode::OpenMicVad));
			if(raw >= 0 && raw <= 1)
				cfg.voiceInputMode = static_cast<VoiceInputMode>(raw);
		}else if(k == "master_voice_vol"){
			cfg.masterVoiceVolumePct = static_cast<uint8_t>(std::clamp<long>(asLong(100), 0, 150));
		}else if(k == "show_nameplates"){
			cfg.showPlayerNameplates = (asLong(1) != 0);
		}else if(k == "direct_host_ip"){
			const std::string clean = detail::CleanCfgLineValue(v, 63u);
			if(!clean.empty())
				cfg.directHostIp = clean;
		}else if(k == "direct_port"){
			cfg.directPort = static_cast<uint16_t>(std::clamp<long>(asLong(kDefaultGamePort), 1, 65535));
		}else if(k == "player_name"){
			cfg.playerName = detail::CleanCfgLineValue(v, 23u);
		}else if(k == "broker_ip"){
			cfg.brokerIp = detail::CleanCfgLineValue(v, 63u);
		}else if(k == "broker_port"){
			cfg.brokerPort = static_cast<uint16_t>(std::clamp<long>(asLong(kDefaultBrokerPort), 1, 65535));
		}
	}
	return cfg;
}

inline bool LoadMultiplayerConfigFromFile(const std::string &path, SavedMultiplayerConfig &out)
{
	if(path.empty()) return false;
	std::ifstream ifs(path);
	if(!ifs) return false;
	std::ostringstream ss;
	ss << ifs.rdbuf();
	out = ParseMultiplayerConfig(ss.str());
	return true;
}

inline bool SaveMultiplayerConfigToFile(const std::string &path, const SavedMultiplayerConfig &cfg)
{
	if(path.empty()) return false;
	std::ofstream ofs(path, std::ios::trunc);
	if(!ofs) return false;
	ofs << SerializeMultiplayerConfig(cfg);
	return ofs.good();
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_MP_CONFIG_STORE_H
