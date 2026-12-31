#include "common.h"
#include "FlatClientApp.h"
#include "DesktopMirror.h"
#include "RenderDebugCore.h"
#include "platform_desktop.h"
#include "WorldSession.h"
#include "PcvrStartup.h"
#include "AssetVariants.h"
#include "QuestUpstatePackage.h"
#include "VehiclePlacement.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace RenderDebug { extern bool sessionActive; }

namespace {
struct FlatClientSessionScope {
	FlatClientSessionScope() { RenderDebug::sessionActive = true; }
	~FlatClientSessionScope() { RenderDebug::sessionActive = false; }
};
}

[[noreturn]] static void FinishFlatClient(int code)
{
	std::cout.flush();
	std::cerr.flush();
#if defined(LIBERTYVR_SHARED_ENGINE) && defined(_WIN32)
	std::fflush(nullptr);
	TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
	std::_Exit(code);
}

#if defined(LIBERTYVR_SHARED_ENGINE) && defined(_WIN32)
extern "C" __declspec(dllexport) int LibertyVrRunFlatClient(int argc, char **argv)
#elif defined(LIBERTYVR_SHARED_ENGINE)
extern "C" __attribute__((visibility("default"))) int LibertyVrRunFlatClient(int argc, char **argv)
#else
int main(int argc, char **argv)
#endif
{
	FlatClientSessionScope sessionScope;
	bool configured = false;
	int failure = 2;
	try {
		pcvrstartup::Arguments utf8(argc, argv);
		argc = int(utf8.values.size());
		argv = utf8.pointers.data();

		std::string data, user;
		bool explicitData = false, explicitUser = false;
		FlatClient::StartupOptions opts{};

		for(int i = 1; i < argc; ++i){
			const std::string arg = argv[i];
			if(arg == "--help" || arg == "-h"){
				std::cout <<
					"Liberty City VR — Stock Flatscreen Multiplayer Test Client & Spectator (no OpenXR/headset required)\n"
					"Usage: libertyvr-flat-client [options]\n"
					"  --game-data DIR          Prepared PC/Xbox/Upstate game data directory (defaults via pcvr-paths.ini)\n"
					"  --user-data DIR          User directory (isolated under <dir>/flat-client-<name>)\n"
					"  --connect <ip[:port]>    Auto-connect to dedicated/listen server on launch\n"
					"  --port <1..65535>        Override server UDP port (default: 23314)\n"
					"  --name <playerName>      Display name on scoreboard (default: FlatTester1)\n"
					"  --first-person           Start in simulated 1st-person VR view instead of stock 3rd-person view\n"
					"  --third-person           Start in stock 3rd-person view (default)\n"
					"  --spectator              Start directly in F2 Free-Fly Spectator & Entity-Owner Inspector\n"
					"  --frames <N>             Render/step at least N frames then exit cleanly\n"
					"  --min-seconds <S>        Run at least S wall-clock seconds before exiting\n"
					"Controls: Tab/Click mouse capture, WASD move, Shift sprint, C crouch, RMB aim, LMB fire,\n"
					"          1-9 weapons, F driver car, G passenger seat, H VR hand mode, V 3rd/1st cam,\n"
					"          F1 toggle connect panel, F2 toggle Free-Fly Spectator & 3D entity labels, F5-F10 wanted stars.\n";
				FinishFlatClient(0);
			}
			if(arg == "--third-person"){ opts.startFirstPerson = false; continue; }
			if(arg == "--first-person"){ opts.startFirstPerson = true; continue; }
			if(arg == "--spectator"){ opts.startSpectator = true; continue; }
			if(arg == "--verify-race-roads"){ opts.verifyRaceRoads = true; continue; }
			if(i + 1 >= argc) throw std::invalid_argument("Missing value for " + arg);
			const std::string val = argv[++i];
			if(arg == "--game-data"){ data = val; explicitData = true; }
			else if(arg == "--user-data"){ user = val; explicitUser = true; }
			else if(arg == "--name"){ opts.playerName = val.empty() ? "FlatTester1" : val.substr(0, 23); }
			else if(arg == "--port"){
				opts.connectPort = static_cast<uint16_t>(std::clamp<unsigned long>(std::stoul(val), 1, 65535));
			}else if(arg == "--connect"){
				const size_t colon = val.rfind(':');
				if(colon != std::string::npos){
					opts.connectIp = val.substr(0, colon);
					opts.connectPort = static_cast<uint16_t>(std::clamp<unsigned long>(std::stoul(val.substr(colon + 1)), 1, 65535));
				}else{
					opts.connectIp = val;
				}
				opts.autoConnect = true;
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
		std::string safeName = opts.playerName;
		for(char &ch : safeName){
			if(!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_'))
				ch = '_';
		}
		if(user.empty())
			user = (std::filesystem::u8path(data).parent_path() / "flat-client-user").u8string();
		user = (std::filesystem::u8path(user) / ("flat-client-" + safeName)).u8string();
		user = std::filesystem::absolute(std::filesystem::u8path(user)).u8string();

		const auto contentPath = std::filesystem::u8path(data);
		const auto userPath = std::filesystem::u8path(user);
		RenderDebug::Check(!RenderDebug::Within(contentPath, userPath) && !RenderDebug::Within(userPath, contentPath),
			"Keep flat-client user and game-data directories separate");

		const bool upstateEnabled = questpackage::Enabled(data);
#ifdef LCVR_UPSTATE_ENGINE
		RenderDebug::Check(questpackage::CanActivate(data), "Upstate package is disabled or changed");
#elif !defined(LIBERTYVR_SHARED_ENGINE)
		if(upstateEnabled){
			const auto sibling = pcvrstartup::ExecutableDirectory() /
#ifdef _WIN32
				"libertyvr-flat-client-upstate.exe";
#else
				"libertyvr-flat-client-upstate";
#endif
			FinishFlatClient(pcvrstartup::DispatchSibling(
				sibling, argc, argv, data, std::filesystem::u8path(user).parent_path().u8string()));
		}
#else
		(void)upstateEnabled;
#endif
#ifdef LIBERTYVR_PORTABLE_ENGINE
		assetvariants::settingsRoot = (std::filesystem::u8path(user) / "configs").u8string();
#endif
		const int variant = assetvariants::Select(data);
		RenderDebug::Check(variant >= 0, "Prepared Classic/Original Xbox data is missing or incomplete");

		opts.userDir = user;
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		failure = 1;
		RenderDebug::Check(platform::configureDesktop(data, user), "Cannot configure local flat-client desktop services");
		configured = true;
		VehiclePlacement::configureRuntime(data, user);
		RenderDebug::Check(Desktop::Open(user), "Cannot create SDL flat-client window");
		const int rc = FlatClient::Run(opts);
		Desktop::Close();
		platform::shutdownDesktop();
		FinishFlatClient(rc);
	}catch(const std::exception &e){
		Desktop::Close();
		if(configured) platform::shutdownDesktop();
		std::cerr << "Flatscreen client: " << e.what() << '\n';
		FinishFlatClient(failure);
	}
}
