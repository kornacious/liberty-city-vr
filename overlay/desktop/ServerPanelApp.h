#pragma once
#ifndef LIBERTYVR_SERVER_PANEL_APP_H
#define LIBERTYVR_SERVER_PANEL_APP_H

#include "NetProtocol.h"

#include <cstdint>
#include <string>

namespace ServerPanel {

struct StartupOptions {
	bool headless = false;
	bool selfTest = false;
	bool autoStart = true;
	bool brokerOnly = false;
	bool enableBroker = false;
	uint16_t port = lcvr::net::kDefaultGamePort;
	bool portExplicit = false;
	uint16_t brokerPort = lcvr::net::kDefaultBrokerPort;
	uint8_t maxPlayers = 16;
	int engineVariant = -1; // -1 = auto (INI or capability/enabled state), 0 = Classic, 1 = Upstate
	std::string serverName = "LCVR Dedicated Server";
	std::string configPath;
	uint64_t maxTicks = 0; // 0 = run until exit/signal
};

int Run(const StartupOptions &opts);

} // namespace ServerPanel

#endif // LIBERTYVR_SERVER_PANEL_APP_H
