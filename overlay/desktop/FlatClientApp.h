#pragma once
#ifndef LIBERTYVR_FLAT_CLIENT_APP_H
#define LIBERTYVR_FLAT_CLIENT_APP_H

#include "NetProtocol.h"

#include <cstdint>
#include <string>

namespace FlatClient {

struct StartupOptions {
	std::string connectIp = "127.0.0.1";
	uint16_t connectPort = lcvr::net::kDefaultGamePort;
	std::string playerName = "FlatTester1";
	std::string userDir;
	bool autoConnect = false;
	bool startFirstPerson = false; // Stock 3rd-person GTA III camera by default
	bool startSpectator = false;   // Start directly in F2 Free-Fly Spectator & Entity Inspector
	unsigned frameLimit = 0;       // 0 = interactive until window closed
	double minSeconds = 0.0;       // Minimum wall-clock seconds before frameLimit exits
	bool verifyRaceRoads = false;  // Print PATH_CAR road snaps for all curated GTA Race circuits then exit
};

int Run(const StartupOptions &opts);

} // namespace FlatClient

#endif // LIBERTYVR_FLAT_CLIENT_APP_H
