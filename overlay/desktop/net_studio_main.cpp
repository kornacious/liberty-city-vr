#include "common.h"
#include "NetStudioApp.h"
#include "DesktopMirror.h"
#include "RenderDebugCore.h"
#include "platform_desktop.h"
#include "WorldSession.h"
#include "PcvrStartup.h"
#include "AssetVariants.h"
#include "QuestUpstatePackage.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

[[noreturn]] static void FinishStudio(int code)
{
	std::cout.flush();
	std::cerr.flush();
	std::_Exit(code);
}

static bool ParseModeArg(const std::string &s, lcvr::net::GameModeId &out)
{
	using lcvr::net::GameModeId;
	if(s == "freeroam")    { out = GameModeId::FreeRoamNoTraffic; return true; }
	if(s == "coop")        { out = GameModeId::FreeRoamCoop; return true; }
	if(s == "dm")          { out = GameModeId::FenTy0_Deathmatch; return true; }
	if(s == "stealth-dm")  { out = GameModeId::FenTy1_DeathmatchStealth; return true; }
	if(s == "tdm")         { out = GameModeId::FenTy2_TeamDeathmatch; return true; }
	if(s == "stealth-tdm") { out = GameModeId::FenTy3_TeamDeathmatchStealth; return true; }
	if(s == "stash-cash")  { out = GameModeId::FenTy4_StashTheCash; return true; }
	if(s == "ctf")         { out = GameModeId::FenTy5_CaptureTheFlag; return true; }
	if(s == "rat-race")    { out = GameModeId::FenTy6_RatRace; return true; }
	if(s == "domination")  { out = GameModeId::FenTy7_Domination; return true; }
	if(s == "survival")    { out = GameModeId::WaveSurvival; return true; }
	if(s == "race")        { out = GameModeId::GtaRace; return true; }
	if(s == "cnc")         { out = GameModeId::CopsAndCrooks; return true; }
	return false;
}

static bool ParseArenaArg(const std::string &s, lcvr::net::ArenaMapId &out)
{
	using lcvr::net::ArenaMapId;
	if(s == "liberty-city") { out = ArenaMapId::LibertyCity; return true; }
	if(s == "portland")     { out = ArenaMapId::Portland; return true; }
	if(s == "redlight")     { out = ArenaMapId::RedLight; return true; }
	if(s == "chinatown")    { out = ArenaMapId::Chinatown; return true; }
	if(s == "tower")        { out = ArenaMapId::TheTower; return true; }
	if(s == "sewer")        { out = ArenaMapId::TheSewer; return true; }
	if(s == "industrial")   { out = ArenaMapId::IndustrialPark; return true; }
	if(s == "docks")        { out = ArenaMapId::TheDocks; return true; }
	if(s == "staunton")     { out = ArenaMapId::Staunton; return true; }
	return false;
}

int main(int argc, char **argv)
{
	bool configured = false;
	int failure = 2;
	try {
		pcvrstartup::Arguments utf8(argc, argv);
		argc = int(utf8.values.size());
		argv = utf8.pointers.data();

		std::string data, user;
		bool explicitData = false, explicitUser = false;
		NetStudio::StartupOptions opts{};

		for(int i = 1; i < argc; ++i){
			const std::string arg = argv[i];
			if(arg == "--help" || arg == "-h"){
				std::cout <<
					"Liberty City VR — Non-VR PC Dedicated Server & World Studio (no OpenXR/headset required)\n"
					"Usage: libertyvr-net-studio [options]\n"
					"  --game-data DIR              Prepared PC/Xbox/Upstate game data directory (defaults via pcvr-paths.ini)\n"
					"  --user-data DIR              User directory (isolated under <dir>/net-studio)\n"
					"  --port <0..65535>            UDP server port (default: " << lcvr::net::kDefaultGamePort << ")\n"
					"  --max-players <2..32>        Max connected players (default: 16)\n"
					"  --mode <name>                freeroam|coop|dm|stealth-dm|tdm|stealth-tdm|stash-cash|ctf|rat-race|domination|survival|race|cnc\n"
					"  --arena <name>               liberty-city|portland|redlight|chinatown|tower|sewer|industrial|docks|staunton\n"
					"  --traffic <off|low|normal>   Ambient traffic/pedestrian density\n"
					"  --wanted <off|per-player|shared> Police wanted policy\n"
					"  --max-wanted <1..6>          Maximum police wanted stars when police enabled\n"
					"  --cheats <allow|disallow>    Allow or disallow multiplayer cheats\n"
					"  --broker <ip[:port]>         Optional LC-XXXX Room-Code STUN/Relay broker\n"
					"  --bots <0..8>                Initial autonomous Sim-VR Bot clients (with --auto-host)\n"
					"  --no-world                   Start with 3D world rendering disabled (dashboard + 2D radar only)\n"
					"  --auto-host                  Start hosting immediately on launch\n"
					"  --frames <N>                 Render/step at least N frames then exit cleanly\n"
					"  --min-seconds <S>            Run at least S wall-clock seconds before exiting\n"
					"  --puppet-test                Spawn and exercise scripted Virtual VR Puppet controls\n"
					"  --multi-island-test          Place Puppet on Staunton while bots roam Portland to verify multi-island streaming\n"
					"Controls: F1 server panel, F2 client simulator, Hold RMB + WASD/QE flycam, Tab/F3 capture Virtual VR Puppet.\n";
				FinishStudio(0);
			}
			if(arg == "--no-world"){ opts.showWorld = false; opts.cliOverrideMask |= NetStudio::kCliOverrideShowWorld; continue; }
			if(arg == "--auto-host"){ opts.autoHost = true; continue; }
			if(arg == "--puppet-test"){ opts.puppetSelfTest = true; continue; }
			if(arg == "--multi-island-test"){ opts.multiIslandTest = true; continue; }
			if(i + 1 >= argc) throw std::invalid_argument("Missing value for " + arg);
			const std::string val = argv[++i];
			if(arg == "--game-data"){ data = val; explicitData = true; }
			else if(arg == "--user-data"){ user = val; explicitUser = true; }
			else if(arg == "--port"){ opts.port = static_cast<uint16_t>(std::clamp<unsigned long>(std::stoul(val), 0, 65535)); opts.cliOverrideMask |= NetStudio::kCliOverridePort; }
			else if(arg == "--max-players"){ opts.maxPlayers = static_cast<uint8_t>(std::clamp<unsigned long>(std::stoul(val), 2, 32)); opts.cliOverrideMask |= NetStudio::kCliOverrideMaxPlayers; }
			else if(arg == "--mode"){ if(!ParseModeArg(val, opts.mode)) throw std::invalid_argument("Unknown mode: " + val); opts.cliOverrideMask |= NetStudio::kCliOverrideMode; }
			else if(arg == "--arena"){ if(!ParseArenaArg(val, opts.arena)) throw std::invalid_argument("Unknown arena: " + val); opts.cliOverrideMask |= NetStudio::kCliOverrideArena; }
			else if(arg == "--traffic"){
				if(val == "off") opts.traffic = lcvr::net::TrafficDensityMode::Off;
				else if(val == "low") opts.traffic = lcvr::net::TrafficDensityMode::Low;
				else if(val == "normal") opts.traffic = lcvr::net::TrafficDensityMode::Normal;
				else throw std::invalid_argument("Unknown traffic: " + val);
				opts.cliOverrideMask |= NetStudio::kCliOverrideTraffic;
			}else if(arg == "--wanted"){
				if(val == "off") opts.wanted = lcvr::net::WantedPolicy::Disabled;
				else if(val == "per-player") opts.wanted = lcvr::net::WantedPolicy::PerPlayer;
				else if(val == "shared") opts.wanted = lcvr::net::WantedPolicy::SharedCoop;
				else throw std::invalid_argument("Unknown wanted policy: " + val);
				opts.cliOverrideMask |= NetStudio::kCliOverrideWanted;
			}else if(arg == "--max-wanted"){
				opts.maxWantedStars = static_cast<uint8_t>(std::clamp<unsigned long>(std::stoul(val), 1, 6));
				opts.cliOverrideMask |= NetStudio::kCliOverrideMaxWantedStars;
			}else if(arg == "--cheats"){
				if(val == "allow") opts.allowCheats = true;
				else if(val == "disallow") opts.allowCheats = false;
				else throw std::invalid_argument("Unknown cheats policy: " + val);
				opts.cliOverrideMask |= NetStudio::kCliOverrideAllowCheats;
			}else if(arg == "--broker"){
				const size_t colon = val.rfind(':');
				if(colon != std::string::npos){
					opts.brokerIp = val.substr(0, colon);
					opts.brokerPort = static_cast<uint16_t>(std::clamp<unsigned long>(std::stoul(val.substr(colon + 1)), 1, 65535));
				}else{
					opts.brokerIp = val;
				}
				opts.cliOverrideMask |= NetStudio::kCliOverrideBroker;
			}else if(arg == "--bots"){
				opts.initialBots = static_cast<int>(std::clamp<unsigned long>(std::stoul(val), 0, 8));
			}else if(arg == "--frames"){
				opts.frameLimit = static_cast<unsigned>(std::clamp<unsigned long>(std::stoul(val), 0, 1000000));
			}else if(arg == "--min-seconds"){
				opts.minSeconds = std::clamp(std::stod(val), 0.0, 300.0);
			}else{
				throw std::invalid_argument("Unknown option: " + arg);
			}
		}

		pcvrstartup::Defaults(pcvrstartup::ExecutableDirectory(), data, user, explicitData, explicitUser);
		RenderDebug::Check(!data.empty(), "Provide --game-data or pcvr-paths.ini");
		data = std::filesystem::absolute(std::filesystem::u8path(data)).u8string();
		if(user.empty())
			user = (std::filesystem::u8path(data).parent_path() / "net-studio-user").u8string();
		user = (std::filesystem::u8path(user) / "net-studio").u8string();
		user = std::filesystem::absolute(std::filesystem::u8path(user)).u8string();

		const auto contentPath = std::filesystem::u8path(data);
		const auto userPath = std::filesystem::u8path(user);
		RenderDebug::Check(!RenderDebug::Within(contentPath, userPath) && !RenderDebug::Within(userPath, contentPath),
			"Keep net-studio user and game-data directories separate");

		const bool upstateEnabled = questpackage::Enabled(data);
#ifdef LCVR_UPSTATE_ENGINE
		RenderDebug::Check(questpackage::CanActivate(data), "Upstate package is disabled or changed");
#else
		if(upstateEnabled){
			const auto sibling = pcvrstartup::ExecutableDirectory() /
#ifdef _WIN32
				"libertyvr-net-studio-upstate.exe";
#else
				"libertyvr-net-studio-upstate";
#endif
			FinishStudio(pcvrstartup::DispatchSibling(
				sibling, argc, argv, data, std::filesystem::u8path(user).parent_path().u8string()));
		}
#endif
		const int variant = assetvariants::Select(data);
		RenderDebug::Check(variant >= 0, "Prepared Classic/Original Xbox data is missing or incomplete");

		opts.userDir = user;
		WorldSession::SetMode(WorldSession::EngineMode::MultiplayerServer);
		failure = 1;
		RenderDebug::Check(platform::configureDesktop(data, user), "Cannot configure local net-studio desktop services");
		configured = true;
		RenderDebug::Check(Desktop::Open(user), "Cannot create SDL net-studio window");
		const int result = NetStudio::Run(opts);
		Desktop::Close();
		platform::shutdownDesktop();
		FinishStudio(result);
	}catch(const std::exception &e){
		Desktop::Close();
		if(configured) platform::shutdownDesktop();
		std::cerr << "Net Studio: " << e.what() << '\n';
		FinishStudio(dynamic_cast<const std::invalid_argument *>(&e) ? 2 : failure);
	}
}
