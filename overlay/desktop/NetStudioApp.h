#pragma once
#ifndef LIBERTYVR_NET_STUDIO_APP_H
#define LIBERTYVR_NET_STUDIO_APP_H

#include "NetManifest.h"
#include "NetProtocol.h"
#include "NetVoiceChat.h"

#include <cstdint>
#include <string>

namespace NetStudio {

struct StartupOptions {
	std::string userDir;
	uint16_t port = lcvr::net::kDefaultGamePort;
	uint8_t maxPlayers = 16;
	std::string serverName = "LCVR Dedicated Studio";
	std::string brokerIp;
	uint16_t brokerPort = lcvr::net::kDefaultBrokerPort;
	lcvr::net::GameModeId mode = lcvr::net::GameModeId::FreeRoamCoop;
	lcvr::net::ArenaMapId arena = lcvr::net::ArenaMapId::Portland;
	lcvr::net::TrafficDensityMode traffic = lcvr::net::TrafficDensityMode::Low;
	lcvr::net::WantedPolicy wanted = lcvr::net::WantedPolicy::SharedCoop;
	uint8_t maxWantedStars = 6;
	bool allowCheats = false;
	lcvr::net::VoiceChannelMode voice = lcvr::net::VoiceChannelMode::Off;
	bool showWorld = true;
	bool autoHost = false;
	int initialBots = 0;
	unsigned frameLimit = 0;
	double minSeconds = 0.0;
	bool puppetSelfTest = false;
};

int Run(const StartupOptions &opts);

} // namespace NetStudio

#endif // LIBERTYVR_NET_STUDIO_APP_H
