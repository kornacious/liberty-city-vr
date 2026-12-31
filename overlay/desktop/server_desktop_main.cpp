#include "ServerPanelApp.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

void PrintHelp()
{
	std::printf(
		"Liberty City VR — Data-Free Dedicated Server (V3 Distributed Architecture)\n"
		"Requires ZERO GTA III game files and ZERO re3 engine linkage.\n\n"
		"Usage: libertyvr-server [options]\n"
		"  --help                         Show this help and exit\n"
		"  --headless                     Run pure CLI headless mode (no window / no Vulkan GPU)\n"
		"  --self-test                    Run in-memory V3 protocol & adoption self-test and exit\n"
		"  --port <0..65535>              UDP listen port (default: %u; 0 = ephemeral)\n"
		"  --max-players <2..32>          Max connected players (default: 16)\n"
		"  --engine <classic|upstate>     Required world engine variant (default: auto from install / classic)\n"
		"  --name <string>                Server display name\n"
		"  --config <path>                INI config path (default: libertyvr_server.ini next to binary)\n"
		"  --broker-port <1..65535>       Also host LC-XXXX Room Broker on UDP port\n"
		"  --broker-only                  Run standalone LC-XXXX Room Broker only\n"
		"  --no-autostart                 Open GUI control panel without auto-starting the server\n"
		"  --ticks <N>                    Run N ticks then exit cleanly (0 = run until signal/close)\n",
		static_cast<unsigned>(lcvr::net::kDefaultGamePort));
}

} // namespace

int main(int argc, char **argv)
{
	ServerPanel::StartupOptions opts{};
	for(int i = 1; i < argc; ++i){
		const std::string arg = argv[i];
		auto needVal = [&](const char *flag) -> const char * {
			if(i + 1 >= argc){
				std::fprintf(stderr, "Missing value for %s\n", flag);
				return nullptr;
			}
			return argv[++i];
		};

		if(arg == "--help" || arg == "-h"){
			PrintHelp();
			return 0;
		}else if(arg == "--headless"){
			opts.headless = true;
		}else if(arg == "--self-test"){
			opts.selfTest = true;
		}else if(arg == "--no-autostart"){
			opts.autoStart = false;
		}else if(arg == "--broker-only"){
			opts.brokerOnly = true;
			opts.enableBroker = true;
			opts.headless = true;
		}else if(arg == "--port"){
			const char *v = needVal("--port");
			if(!v) return 2;
			opts.port = static_cast<uint16_t>(std::strtoul(v, nullptr, 10));
			opts.portExplicit = true;
		}else if(arg == "--broker-port"){
			const char *v = needVal("--broker-port");
			if(!v) return 2;
			opts.brokerPort = static_cast<uint16_t>(std::strtoul(v, nullptr, 10));
			opts.enableBroker = true;
		}else if(arg == "--max-players"){
			const char *v = needVal("--max-players");
			if(!v) return 2;
			opts.maxPlayers = static_cast<uint8_t>(std::clamp<unsigned long>(std::strtoul(v, nullptr, 10), 2, 32));
		}else if(arg == "--engine"){
			const char *v = needVal("--engine");
			if(!v) return 2;
			if(std::strcmp(v, "classic") == 0 || std::strcmp(v, "stock") == 0){
				opts.engineVariant = 0;
			}else if(std::strcmp(v, "upstate") == 0){
				opts.engineVariant = 1;
			}else{
				std::fprintf(stderr, "Invalid --engine value '%s' (expected 'classic' or 'upstate')\n", v);
				return 2;
			}
		}else if(arg == "--name"){
			const char *v = needVal("--name");
			if(!v) return 2;
			opts.serverName = v;
		}else if(arg == "--config"){
			const char *v = needVal("--config");
			if(!v) return 2;
			opts.configPath = v;
		}else if(arg == "--ticks"){
			const char *v = needVal("--ticks");
			if(!v) return 2;
			opts.maxTicks = std::strtoull(v, nullptr, 10);
		}else{
			std::fprintf(stderr, "Unknown option: %s\n", arg.c_str());
			PrintHelp();
			return 2;
		}
	}

	return ServerPanel::Run(opts);
}
