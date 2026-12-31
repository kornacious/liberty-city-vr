#include "FlatOverlaySettings.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

int main()
{
	using namespace FlatClient;

	// 1. All overlay toggles default to ON (true).
	const OverlaySettings def{};
	assert(def.gameplayHud);
	assert(def.weaponPanel);
	assert(def.clock);
	assert(def.subtitles);
	assert(def.cutsceneBorders);
	assert(def.loadingScreens);
	assert(def.screenFades);
	assert(def.helpHints);
	assert(def.missionTitle);
	assert(def.missionPassed);
	assert(def.areaNames);
	assert(def.vehicleNames);
	assert(def.radioStationName);
	assert(def.weaponScopes);
	assert(def.aimCrosshair);
	assert(def.netPagerAlerts);
	assert(def.mpModeAndVoiceHud);
	assert(def.entityOwnerLabels);

	const std::filesystem::path tmpDir =
		std::filesystem::temp_directory_path() / "lcvr_test_flat_overlay_settings";
	std::error_code ec;
	std::filesystem::remove_all(tmpDir, ec);
	const std::filesystem::path iniPath = OverlaySettingsPath(tmpDir.u8string());
	assert(iniPath.filename() == "flat_overlays.ini");

	// 2. Missing file returns false and leaves every option ON.
	OverlaySettings loaded{};
	loaded.subtitles = false;
	assert(!LoadOverlaySettings(iniPath, loaded));
	assert(loaded == def);

	// 3. Round-trip every single field toggled OFF individually.
	bool OverlaySettings::*const kFields[] = {
		&OverlaySettings::gameplayHud,
		&OverlaySettings::weaponPanel,
		&OverlaySettings::clock,
		&OverlaySettings::subtitles,
		&OverlaySettings::cutsceneBorders,
		&OverlaySettings::loadingScreens,
		&OverlaySettings::screenFades,
		&OverlaySettings::helpHints,
		&OverlaySettings::missionTitle,
		&OverlaySettings::missionPassed,
		&OverlaySettings::areaNames,
		&OverlaySettings::vehicleNames,
		&OverlaySettings::radioStationName,
		&OverlaySettings::weaponScopes,
		&OverlaySettings::aimCrosshair,
		&OverlaySettings::netPagerAlerts,
		&OverlaySettings::mpModeAndVoiceHud,
		&OverlaySettings::entityOwnerLabels,
	};
	for(auto field : kFields){
		OverlaySettings s{};
		s.*field = false;
		assert(SaveOverlaySettings(iniPath, s));
		OverlaySettings roundTrip{};
		assert(LoadOverlaySettings(iniPath, roundTrip));
		assert(roundTrip == s);
		assert(!(roundTrip.*field));
	}

	// 4. All OFF round-trips cleanly and overwrites existing file cleanly.
	OverlaySettings allOff{};
	for(auto field : kFields)
		allOff.*field = false;
	assert(SaveOverlaySettings(iniPath, allOff));
	assert(LoadOverlaySettings(iniPath, loaded));
	assert(loaded == allOff);

	// 5. UTF-8 BOM, CRLF, comments, case-insensitive keys/values, foreign sections, and invalid values.
	{
		std::ofstream out(iniPath, std::ios::binary | std::ios::trunc);
		out << "\xEF\xBB\xBF"
		    << "[OtherSection]\r\n"
		    << "Subtitles=0\r\n"
		    << "[flatoverlays] ; comment\r\n"
		    << "  subtitles = false # inline comment\r\n"
		    << "LoadingScreens = OFF\r\n"
		    << "HelpHints = no\r\n"
		    << "ScreenFades = bogus_value\r\n"
		    << "UnknownKey = 0\r\n";
	}
	assert(LoadOverlaySettings(iniPath, loaded));
	assert(!loaded.subtitles);
	assert(!loaded.loadingScreens);
	assert(!loaded.helpHints);
	assert(loaded.screenFades); // Invalid value preserves default ON
	assert(loaded.gameplayHud); // Unspecified keys preserve default ON

	std::filesystem::remove_all(tmpDir, ec);
	std::printf("test-flat-overlay-settings: OK\n");
	return 0;
}
