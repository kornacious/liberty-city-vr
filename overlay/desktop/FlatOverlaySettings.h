#pragma once
#ifndef LIBERTYVR_FLAT_OVERLAY_SETTINGS_H
#define LIBERTYVR_FLAT_OVERLAY_SETTINGS_H

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace FlatClient {

struct OverlaySettings {
	// All HUD & overlay elements default to ON.
	bool gameplayHud = true;       // Health, armour, money, wanted stars, radar, timer
	bool weaponPanel = true;       // Weapon icon & ammo counter
	bool clock = true;             // In-game clock
	bool subtitles = true;         // Cutscene & mission subtitles
	bool cutsceneBorders = true;   // Widescreen letterbox bars during cutscenes
	bool loadingScreens = true;    // Startup & world-transition loading screens
	bool screenFades = true;       // Solid & splash screen fades
	bool helpHints = true;         // Top-left help-box hints & tips
	bool missionTitle = true;      // Mission start titles
	bool missionPassed = true;     // Mission passed banners
	bool areaNames = true;         // Area / zone names
	bool vehicleNames = true;      // Vehicle names
	bool radioStationName = true;  // Radio station name banner
	bool weaponScopes = true;      // Sniper / Rocket / M16 optical scopes & sights
	bool aimCrosshair = true;      // Center aim crosshair
	bool netPagerAlerts = true;    // Net / sandbox pager toasts
	bool mpModeAndVoiceHud = true; // Multiplayer mode HUD strip & voice pill
	bool entityOwnerLabels = true; // 3D entity-owner inspector labels

	bool operator==(const OverlaySettings &o) const
	{
		return gameplayHud == o.gameplayHud &&
			weaponPanel == o.weaponPanel &&
			clock == o.clock &&
			subtitles == o.subtitles &&
			cutsceneBorders == o.cutsceneBorders &&
			loadingScreens == o.loadingScreens &&
			screenFades == o.screenFades &&
			helpHints == o.helpHints &&
			missionTitle == o.missionTitle &&
			missionPassed == o.missionPassed &&
			areaNames == o.areaNames &&
			vehicleNames == o.vehicleNames &&
			radioStationName == o.radioStationName &&
			weaponScopes == o.weaponScopes &&
			aimCrosshair == o.aimCrosshair &&
			netPagerAlerts == o.netPagerAlerts &&
			mpModeAndVoiceHud == o.mpModeAndVoiceHud &&
			entityOwnerLabels == o.entityOwnerLabels;
	}

	bool operator!=(const OverlaySettings &o) const { return !(*this == o); }
};

namespace detail {

inline std::string TrimCopy(const std::string &in)
{
	size_t b = 0;
	while(b < in.size() && std::isspace(static_cast<unsigned char>(in[b])))
		++b;
	size_t e = in.size();
	while(e > b && std::isspace(static_cast<unsigned char>(in[e - 1])))
		--e;
	return in.substr(b, e - b);
}

inline std::string LowerCopy(std::string s)
{
	for(char &c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

inline bool ParseBoolValue(const std::string &raw, bool &out)
{
	const std::string v = LowerCopy(TrimCopy(raw));
	if(v == "1" || v == "true" || v == "yes" || v == "on"){
		out = true;
		return true;
	}
	if(v == "0" || v == "false" || v == "no" || v == "off"){
		out = false;
		return true;
	}
	return false;
}

} // namespace detail

inline std::filesystem::path OverlaySettingsPath(const std::string &userDir)
{
	if(userDir.empty())
		return {};
	return std::filesystem::u8path(userDir) / "flat_overlays.ini";
}

inline bool LoadOverlaySettings(const std::filesystem::path &path, OverlaySettings &out)
{
	out = OverlaySettings{};
	if(path.empty())
		return false;
	std::ifstream in(path, std::ios::binary);
	if(!in)
		return false;

	std::string line;
	bool firstLine = true;
	bool inTargetSection = true;
	while(std::getline(in, line)){
		if(firstLine){
			firstLine = false;
			if(line.size() >= 3 &&
			   static_cast<unsigned char>(line[0]) == 0xEF &&
			   static_cast<unsigned char>(line[1]) == 0xBB &&
			   static_cast<unsigned char>(line[2]) == 0xBF){
				line.erase(0, 3);
			}
		}
		if(!line.empty() && line.back() == '\r')
			line.pop_back();
		const size_t commentPos = line.find_first_of(";#");
		if(commentPos != std::string::npos)
			line.erase(commentPos);
		line = detail::TrimCopy(line);
		if(line.empty())
			continue;
		if(line.front() == '[' && line.back() == ']'){
			const std::string sec = detail::LowerCopy(detail::TrimCopy(line.substr(1, line.size() - 2)));
			inTargetSection = (sec == "flatoverlays");
			continue;
		}
		if(!inTargetSection)
			continue;
		const size_t eq = line.find('=');
		if(eq == std::string::npos)
			continue;
		const std::string key = detail::LowerCopy(detail::TrimCopy(line.substr(0, eq)));
		bool val = true;
		if(!detail::ParseBoolValue(line.substr(eq + 1), val))
			continue;

		if(key == "gameplayhud") out.gameplayHud = val;
		else if(key == "weaponpanel") out.weaponPanel = val;
		else if(key == "clock") out.clock = val;
		else if(key == "subtitles") out.subtitles = val;
		else if(key == "cutsceneborders") out.cutsceneBorders = val;
		else if(key == "loadingscreens") out.loadingScreens = val;
		else if(key == "screenfades") out.screenFades = val;
		else if(key == "helphints") out.helpHints = val;
		else if(key == "missiontitle") out.missionTitle = val;
		else if(key == "missionpassed") out.missionPassed = val;
		else if(key == "areanames") out.areaNames = val;
		else if(key == "vehiclenames") out.vehicleNames = val;
		else if(key == "radiostationname") out.radioStationName = val;
		else if(key == "weaponscopes") out.weaponScopes = val;
		else if(key == "aimcrosshair") out.aimCrosshair = val;
		else if(key == "netpageralerts") out.netPagerAlerts = val;
		else if(key == "mpmodeandvoicehud") out.mpModeAndVoiceHud = val;
		else if(key == "entityownerlabels") out.entityOwnerLabels = val;
	}
	return true;
}

inline bool SaveOverlaySettings(const std::filesystem::path &path, const OverlaySettings &s)
{
	if(path.empty())
		return false;
	std::error_code ec;
	if(path.has_parent_path())
		std::filesystem::create_directories(path.parent_path(), ec);

	const std::filesystem::path tmp = std::filesystem::u8path(path.u8string() + ".partial");
	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		if(!out)
			return false;
		out << "[FlatOverlays]\n";
		out << "GameplayHud=" << (s.gameplayHud ? 1 : 0) << '\n';
		out << "WeaponPanel=" << (s.weaponPanel ? 1 : 0) << '\n';
		out << "Clock=" << (s.clock ? 1 : 0) << '\n';
		out << "Subtitles=" << (s.subtitles ? 1 : 0) << '\n';
		out << "CutsceneBorders=" << (s.cutsceneBorders ? 1 : 0) << '\n';
		out << "LoadingScreens=" << (s.loadingScreens ? 1 : 0) << '\n';
		out << "ScreenFades=" << (s.screenFades ? 1 : 0) << '\n';
		out << "HelpHints=" << (s.helpHints ? 1 : 0) << '\n';
		out << "MissionTitle=" << (s.missionTitle ? 1 : 0) << '\n';
		out << "MissionPassed=" << (s.missionPassed ? 1 : 0) << '\n';
		out << "AreaNames=" << (s.areaNames ? 1 : 0) << '\n';
		out << "VehicleNames=" << (s.vehicleNames ? 1 : 0) << '\n';
		out << "RadioStationName=" << (s.radioStationName ? 1 : 0) << '\n';
		out << "WeaponScopes=" << (s.weaponScopes ? 1 : 0) << '\n';
		out << "AimCrosshair=" << (s.aimCrosshair ? 1 : 0) << '\n';
		out << "NetPagerAlerts=" << (s.netPagerAlerts ? 1 : 0) << '\n';
		out << "MpModeAndVoiceHud=" << (s.mpModeAndVoiceHud ? 1 : 0) << '\n';
		out << "EntityOwnerLabels=" << (s.entityOwnerLabels ? 1 : 0) << '\n';
		out.flush();
		if(!out)
			return false;
	}

	std::filesystem::rename(tmp, path, ec);
	if(ec){
		// Windows std::filesystem::rename can fail if destination exists.
		std::error_code rmEc;
		std::filesystem::remove(path, rmEc);
		ec.clear();
		std::filesystem::rename(tmp, path, ec);
		if(ec){
			std::filesystem::remove(tmp, rmEc);
			return false;
		}
	}
	return true;
}

} // namespace FlatClient

#endif // LIBERTYVR_FLAT_OVERLAY_SETTINGS_H
